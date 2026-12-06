#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Networking/NetworkTestUtils.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Networking/NetworkCodec.h"
#include "Melaphyre/Networking/NetworkComponents.h"
#include "Melaphyre/Networking/NetworkProtocol.h"
#include "Melaphyre/Networking/NetworkSession.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Networking/NetworkTransport.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Hostile peers and scripts that act while the network system is in the middle of its work (the security
// review of Docs/Design/Networking.md §7): every case here once crashed, faulted a game script or let a
// client speak for another. Peers talk over the in-memory transport, so each batch of events is exact.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr float FrameTime = 1.0f / 60.0f;

	// The game name and version a server of this test process expects in a Hello.
	NetworkSessionSettings ServerGameSettings()
	{
		NetworkSessionSettings settings;
		const ProjectSettings defaults;
		settings.GameName = defaults.Name;
		settings.GameVersion = defaults.Version;
		if (const Ref<Project>& project = Project::GetActive())
		{
			settings.GameName = project->GetSettings().Name;
			settings.GameVersion = project->GetSettings().Version;
		}
		return settings;
	}

	void UseMemory(NetworkSystem& network, MemoryNetwork& memory)
	{
		network.SetTransportFactory([&memory]() -> Scope<NetworkTransport> { return memory.CreateTransport(); });
	}

	// A client that speaks the protocol by hand: whatever bytes a test wants, in one batch.
	class RawClient
	{
	public:
		RawClient(MemoryNetwork& network, uint16_t port)
			: m_Transport(network.CreateTransport())
		{
			Result<TransportConnection> connection = m_Transport->Connect("127.0.0.1", port, NetworkProtocolVersion, TransportLimits());
			REQUIRE(connection.IsOk());
			m_Connection = *connection;
		}

		void SendHello()
		{
			HelloMessage hello;
			hello.GameName = ServerGameSettings().GameName;
			hello.GameVersion = ServerGameSettings().GameVersion;
			NetworkWriter writer;
			EncodeHello(writer, hello);
			SendBytes(writer.GetData());
		}

		void SendMessage(const std::string& name, const Value& data)
		{
			NetworkWriter writer;
			REQUIRE(EncodeUserMessage(writer, UserMessage{ 0, name, data }, nullptr, NetworkValueLimits()).IsOk());
			SendBytes(writer.GetData());
		}

		void SendBytes(const std::vector<uint8_t>& bytes) { REQUIRE(m_Transport->Send(m_Connection, 0, bytes, true)); }

		// The reason the server gave when it dropped this client (none while connected).
		std::optional<NetworkDisconnectReason> GetDropReason()
		{
			while (std::optional<TransportEvent> event = m_Transport->Poll(0))
			{
				if (event->Type == TransportEventType::Disconnected)
					m_Dropped = NetworkDisconnectReasonFromWire(event->Data, true);
			}
			return m_Dropped;
		}
	private:
		Scope<MemoryTransport> m_Transport;
		TransportConnection m_Connection = NoTransportConnection;
		std::optional<NetworkDisconnectReason> m_Dropped;
	};

	// A networked prefab (NetworkIdentity, NetworkTransform without interpolation), with a script if given.
	struct TestPrefab
	{
		Ref<Prefab> Asset;
		AssetHandle Handle = 0;

		explicit TestPrefab(AssetHandle script = 0)
		{
			Ref<Scene> source = CreateRef<Scene>("Prefab Source");
			Entity root = source->CreateEntity("Bomb");
			root.AddComponent<NetworkIdentityComponent>();
			root.AddComponent<NetworkTransformComponent>().Interpolate = false;
			if (script != 0)
			{
				ScriptComponent scripts;
				scripts.Scripts.push_back(ScriptEntry{ script, true, Value::Map() });
				root.AddComponent<ScriptComponent>(std::move(scripts));
			}
			Asset = Prefab::CreateFromEntity(root);
			Handle = AssetManager::AddMemoryAsset(Asset);
		}

		~TestPrefab()
		{
			AssetManager::RemoveMemoryAsset(Handle);
		}
	};

	// A running scene of its own (a peer without scripts of interest).
	struct RunningScene
	{
		Ref<Scene> World;
		NetworkSystem* Network = nullptr;

		RunningScene(const std::string& name, MemoryNetwork& memory)
			: World(CreateRef<Scene>(name))
		{
			World->OnRuntimeStart();
			Network = NetworkSystem::Get(*World);
			REQUIRE(Network);
			UseMemory(*Network, memory);
		}

		~RunningScene()
		{
			World->OnRuntimeStop();
		}

		void Step() { World->OnUpdateRuntime(FrameTime); }
	};

	bool HasMessage(const std::vector<NetworkSessionEvent>& events, std::string_view name)
	{
		for (const NetworkSessionEvent& event : events)
		{
			if (event.Type == NetworkSessionEventType::Message && event.Message.Name == name)
				return true;
		}
		return false;
	}

	void Collect(std::vector<NetworkSessionEvent>&& events, std::vector<NetworkSessionEvent>& into)
	{
		for (NetworkSessionEvent& event : events)
			into.push_back(std::move(event));
	}

	// Answers every question; OnPeerConnected greets the newcomer (a send to it).
	constexpr std::string_view LobbyScript = R"lua(local Lobby = {}
function Lobby:OnCreate() self.joined = {} self.left = {} self.answers = 0 end
function Lobby:OnPeerConnected(peer)
	table.insert(self.joined, peer)
	Network.Send(peer, "Welcome", peer)
end
function Lobby:OnPeerDisconnected(peer, reason) table.insert(self.left, peer) end
function Lobby:OnNetworkMessage(peer, name, data)
	if name == "Ask" then
		Network.Send(peer, "Answer", data)
		self.answers = self.answers + 1
	end
end
return Lobby
)lua";

	// Records scene-wide and entity messages apart.
	constexpr std::string_view MoverScript = R"lua(local Mover = {}
function Mover:OnCreate() self.scene = {} self.own = {} end
function Mover:OnNetworkMessage(peer, name, data) table.insert(self.scene, name .. ":" .. peer) end
function Mover:OnNetworkEntityMessage(peer, name, data) table.insert(self.own, name .. ":" .. peer) end
return Mover
)lua";

	constexpr std::string_view DisconnectOnServerScript = R"lua(local Saboteur = {}
function Saboteur:OnCreate() if Network.isServer then Network.Disconnect() end end
return Saboteur
)lua";

	constexpr std::string_view UnnetworkOnServerScript = R"lua(local Saboteur = {}
function Saboteur:OnCreate() if Network.isServer then self.entity:RemoveComponent("NetworkIdentity") end end
return Saboteur
)lua";

	constexpr std::string_view DisconnectOnClientScript = R"lua(local Saboteur = {}
function Saboteur:OnCreate() if Network.isClient then Network.Disconnect() end end
return Saboteur
)lua";

}

TEST_SUITE("Networking")
{
	TEST_CASE("Network hardening: a client dropped in the batch it joined never reaches the scripts, which keep working")
	{
		// The network outlives every transport, the fixture's scene's too.
		MemoryNetwork memory;
		ScriptingFixture fixture;
		fixture.CreateEntityWithScripts("Lobby", { fixture.AddScript("Lobby", LobbyScript) });
		fixture.Start();
		NetworkSystem* server = NetworkSystem::Get(fixture.GetScene());
		REQUIRE(server);
		UseMemory(*server, memory);
		Result<uint16_t> port = server->StartServer("127.0.0.1", 0, 8, false);
		REQUIRE(port.IsOk());
		const auto lobby = [&]() { return fixture.Run("local l = Scene.FindEntityByName('Lobby'):GetScript('Lobby') return table.concat(l.joined, ' ') .. '|' .. table.concat(l.left, ' ') .. '|' .. l.answers"); };
		LogCapture log;

		// A valid Hello, then garbage in the same batch: accepted, then dropped. The scripts hear of neither,
		// so OnPeerConnected never greets (or spawns for) a peer that is gone.
		RawClient attacker(memory, *port);
		attacker.SendHello();
		attacker.SendBytes({ 0xFF });
		fixture.Step(1);
		CHECK(attacker.GetDropReason() == NetworkDisconnectReason::MalformedData);
		CHECK(lobby() == "||0");

		// A question, then garbage: the answer has nobody to go to, which is no error for the script.
		RawClient asker(memory, *port);
		asker.SendHello();
		fixture.Step(1);
		CHECK(lobby() == "2||0");
		asker.SendMessage("Ask", Value::Int(5));
		asker.SendBytes({ 0xFF });
		fixture.Step(1);
		CHECK(asker.GetDropReason() == NetworkDisconnectReason::MalformedData);
		CHECK(lobby() == "2|2|1");

		// The behaviour was never faulted: a real client joins and gets its answer.
		NetworkSession client(memory.CreateTransport());
		REQUIRE(client.Connect("127.0.0.1", *port, ServerGameSettings()).IsOk());
		std::vector<NetworkSessionEvent> received;
		REQUIRE(RunUntil([&]() { return client.IsConnected(); }, [&]() {
			Collect(client.Update(0.0), received);
			fixture.Step(1);
		}, 20));
		REQUIRE(client.Send(ServerPeerId, UserMessage{ 0, "Ask", Value::Int(7) }, true).IsOk());
		REQUIRE(RunUntil([&]() { return HasMessage(received, "Answer"); }, [&]() {
			fixture.Step(1);
			Collect(client.Update(0.0), received);
		}, 20));
		CHECK(HasMessage(received, "Welcome"));
		CHECK(lobby() == "2 3|2|2");
		CHECK_FALSE(log.Contains("Network.Send", LogLevel::Error));
	}

	TEST_CASE("Network hardening: a scene-wide message never reaches OnNetworkEntityMessage, which hears only the owner")
	{
		// The network outlives every transport, the fixture's scene's too.
		MemoryNetwork memory;
		ScriptingFixture fixture;
		Entity player = fixture.CreateEntityWithScripts("Player", { fixture.AddScript("Mover", MoverScript) });
		player.AddComponent<NetworkIdentityComponent>();
		fixture.Start();
		NetworkSystem* server = NetworkSystem::Get(fixture.GetScene());
		REQUIRE(server);
		UseMemory(*server, memory);
		Result<uint16_t> port = server->StartServer("127.0.0.1", 0, 8, false);
		REQUIRE(port.IsOk());
		const uint32_t networkId = player.GetComponent<NetworkIdentityComponent>().NetworkId;
		REQUIRE(networkId != 0);
		NetworkSession client(memory.CreateTransport());
		REQUIRE(client.Connect("127.0.0.1", *port, ServerGameSettings()).IsOk());
		REQUIRE(RunUntil([&]() { return client.IsConnected(); }, [&]() {
			(void)client.Update(0.0);
			fixture.Step(1);
		}, 20));
		const auto mover = [&]() { return fixture.Run("local m = Scene.FindEntityByName('Player'):GetScript('Mover') return table.concat(m.scene, ' ') .. '|' .. table.concat(m.own, ' ')"); };

		// Any client may send a scene-wide message: it never looks like the entity's own.
		REQUIRE(client.Send(ServerPeerId, UserMessage{ 0, "Move", Value::Int(1) }, true).IsOk());
		fixture.Step(1);
		CHECK(mover() == "Move:1|");
		// An entity message from a client that does not own the entity is dropped.
		REQUIRE(client.Send(ServerPeerId, UserMessage{ networkId, "Move", Value::Int(2) }, true).IsOk());
		fixture.Step(1);
		CHECK(mover() == "Move:1|");
		CHECK(server->GetStats(1)->Rejected == 1);
		// Once it owns it, its entity messages arrive.
		REQUIRE(server->SetOwner(player, 1).IsOk());
		REQUIRE(client.Send(ServerPeerId, UserMessage{ networkId, "Move", Value::Int(3) }, true).IsOk());
		fixture.Step(1);
		CHECK(mover() == "Move:1|Move:1");
	}

	TEST_CASE("Network hardening: scripts that end the session or drop the identity while a spawn creates them")
	{
		// The network outlives every transport, the fixture's scene's too.
		MemoryNetwork memory;
		ScriptingFixture fixture;
		const TestPrefab disconnects(fixture.AddScript("DisconnectOnServer", DisconnectOnServerScript));
		const TestPrefab unnetworks(fixture.AddScript("UnnetworkOnServer", UnnetworkOnServerScript));
		fixture.Start();
		NetworkSystem* server = NetworkSystem::Get(fixture.GetScene());
		REQUIRE(server);
		UseMemory(*server, memory);

		// OnCreate ends the session in the middle of Spawn: an error, no crash, no half-made entity.
		REQUIRE(server->StartServer("127.0.0.1", 0, 4, false).IsOk());
		Result<Entity> spawned = server->Spawn(*disconnects.Asset, disconnects.Handle, glm::vec3(0.0f), std::nullopt, ServerPeerId);
		REQUIRE(spawned.IsError());
		CHECK(spawned.GetError().find("session ended") != std::string::npos);
		CHECK(server->GetRole() == NetworkRole::Offline);
		fixture.Step(1);
		CHECK_FALSE(static_cast<bool>(fixture.GetScene().FindEntityByName("Bomb")));

		// OnCreate removes the NetworkIdentity: an error, and the server goes on.
		REQUIRE(server->StartServer("127.0.0.1", 0, 4, false).IsOk());
		spawned = server->Spawn(*unnetworks.Asset, unnetworks.Handle, glm::vec3(0.0f), std::nullopt, ServerPeerId);
		REQUIRE(spawned.IsError());
		CHECK(spawned.GetError().find("removed") != std::string::npos);
		CHECK(server->IsServer());
		CHECK(server->GetNetworkedEntityCount() == 0);
		fixture.Step(1);
		CHECK_FALSE(static_cast<bool>(fixture.GetScene().FindEntityByName("Bomb")));
	}

	TEST_CASE("Network hardening: a client script that ends the session while a spawn arrives")
	{
		// The network outlives every transport, the fixture's scene's too.
		MemoryNetwork memory;
		ScriptingFixture fixture;
		const TestPrefab prefab(fixture.AddScript("DisconnectOnClient", DisconnectOnClientScript));
		fixture.Start();
		RunningScene server("Server", memory);
		Result<uint16_t> port = server.Network->StartServer("127.0.0.1", 0, 4, false);
		REQUIRE(port.IsOk());
		NetworkSystem* client = NetworkSystem::Get(fixture.GetScene());
		REQUIRE(client);
		UseMemory(*client, memory);
		REQUIRE(client->Connect("127.0.0.1", *port).IsOk());
		REQUIRE(RunUntil([&]() { return client->IsConnected(); }, [&]() {
			fixture.Step(1);
			server.Step();
		}, 20));

		// The copy's OnCreate disconnects in the middle of the client's spawn handling.
		REQUIRE(server.Network->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(1.0f, 0.0f, 0.0f), std::nullopt, ServerPeerId).IsOk());
		server.Step();
		fixture.Step(1);
		CHECK(client->GetRole() == NetworkRole::Offline);
		CHECK(client->GetNetworkedEntityCount() == 0);
		fixture.Step(1);
		CHECK_FALSE(static_cast<bool>(fixture.GetScene().FindEntityByName("Bomb")));
		// The server saw the client leave and still serves.
		REQUIRE(RunUntil([&]() { return server.Network->GetPeers().empty(); }, [&]() { server.Step(); }, 20));
		CHECK(server.Network->IsServer());
	}

	TEST_CASE("Network hardening: network IDs wrap around past 0 and the IDs in use")
	{
		MemoryNetwork memory;
		const TestPrefab prefab;
		RunningScene server("Server", memory);
		Entity beacon = server.World->CreateEntity("Beacon");
		beacon.AddComponent<NetworkIdentityComponent>();
		Result<uint16_t> port = server.Network->StartServer("127.0.0.1", 0, 4, false);
		REQUIRE(port.IsOk());
		CHECK(beacon.GetComponent<NetworkIdentityComponent>().NetworkId == 1u);
		RunningScene client("Client", memory);
		REQUIRE(client.Network->Connect("127.0.0.1", *port).IsOk());
		REQUIRE(RunUntil([&]() { return client.Network->IsConnected(); }, [&]() {
			client.Step();
			server.Step();
		}, 20));

		server.Network->SetNextNetworkId(UINT32_MAX);
		Result<Entity> last = server.Network->Spawn(*prefab.Asset, prefab.Handle, std::nullopt, std::nullopt, ServerPeerId);
		Result<Entity> wrapped = server.Network->Spawn(*prefab.Asset, prefab.Handle, std::nullopt, std::nullopt, ServerPeerId);
		REQUIRE(last.IsOk());
		REQUIRE(wrapped.IsOk());
		CHECK(last->GetComponent<NetworkIdentityComponent>().NetworkId == UINT32_MAX);
		// Not 0 (malformed for every client) and not 1 (the beacon's).
		CHECK(wrapped->GetComponent<NetworkIdentityComponent>().NetworkId == 2u);
		// The client's scene has no beacon of its own (its binding is ignored): the two spawns.
		REQUIRE(RunUntil([&]() { return client.Network->GetNetworkedEntityCount() == 2; }, [&]() {
			server.Step();
			client.Step();
		}, 20));
		CHECK(client.Network->IsConnected());
	}

	TEST_CASE("Network hardening: a server never sends a transform that is not finite or out of bounds")
	{
		MemoryNetwork memory;
		const TestPrefab prefab;
		RunningScene server("Server", memory);
		Result<uint16_t> port = server.Network->StartServer("127.0.0.1", 0, 4, false);
		REQUIRE(port.IsOk());
		RunningScene client("Client", memory);
		REQUIRE(client.Network->Connect("127.0.0.1", *port).IsOk());
		const auto step = [&]() {
			server.Step();
			client.Step();
		};
		REQUIRE(RunUntil([&]() { return client.Network->IsConnected(); }, step, 20));
		Result<Entity> spawned = server.Network->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(1.0f, 2.0f, 3.0f), std::nullopt, ServerPeerId);
		REQUIRE(spawned.IsOk());
		const uint32_t networkId = spawned->GetComponent<NetworkIdentityComponent>().NetworkId;
		REQUIRE(RunUntil([&]() { return static_cast<bool>(client.Network->FindEntity(networkId)); }, step, 20));

		// Not finite: left out of the snapshots (once warned), so no client is disconnected over it.
		LogCapture log;
		spawned->GetTransform().Translation = glm::vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
		for (int i = 0; i < 10; i++)
			step();
		CHECK(client.Network->IsConnected());
		CHECK(log.Contains("is not finite", LogLevel::Warning));
		CHECK(client.Network->FindEntity(networkId).GetTransform().Translation == glm::vec3(1.0f, 2.0f, 3.0f));
		// Far out: clamped to the bound clients accept.
		spawned->GetTransform().Translation = glm::vec3(1e20f, 0.0f, 0.0f);
		REQUIRE(RunUntil([&]() { return client.Network->FindEntity(networkId).GetTransform().Translation.x == NetworkMaxCoordinate; }, step, 40));
		CHECK(client.Network->IsConnected());
	}

	TEST_CASE("Network hardening: a hostile server's unknown prefabs, duplicates and bindings are ignored, huge coordinates disconnect")
	{
		MemoryNetwork memory;
		const TestPrefab prefab;
		Scope<MemoryTransport> server = memory.CreateTransport();
		REQUIRE(server->Listen("127.0.0.1", 0, 4, TransportLimits()).IsOk());
		RunningScene client("Client", memory);
		REQUIRE(client.Network->Connect("127.0.0.1", server->GetPort()).IsOk());
		client.Step(); // connected: Hello goes out
		TransportConnection connection = NoTransportConnection;
		while (std::optional<TransportEvent> event = server->Poll(0))
		{
			if (event->Type == TransportEventType::Connected)
				connection = event->Connection;
		}
		REQUIRE(connection != NoTransportConnection);
		const auto send = [&](const std::function<void(NetworkWriter&)>& encode) {
			NetworkWriter writer;
			encode(writer);
			REQUIRE(server->Send(connection, static_cast<uint8_t>(NetworkChannel::Reliable), writer.GetData(), true));
		};
		NetworkTransformState placed;
		placed.Mask = NetworkTransformState::HasPosition;
		placed.Position = glm::vec3(1.0f);
		LogCapture log;
		send([](NetworkWriter& writer) { EncodeWelcome(writer, WelcomeMessage{ 1, 60, 30, 0 }); });
		send([&](NetworkWriter& writer) { EncodeSpawn(writer, SpawnMessage{ 4, AssetHandle(123456789), ServerPeerId, placed }); });
		send([&](NetworkWriter& writer) { EncodeSpawn(writer, SpawnMessage{ 5, prefab.Handle, ServerPeerId, placed }); });
		send([&](NetworkWriter& writer) { EncodeSpawn(writer, SpawnMessage{ 5, prefab.Handle, ServerPeerId, placed }); });
		send([&](NetworkWriter& writer) { EncodeBind(writer, BindMessage{ 6, UUID(987654321), ServerPeerId, placed }); });
		send([](NetworkWriter& writer) { EncodeReady(writer); });
		client.Step();
		CHECK(client.Network->IsConnected());
		CHECK(client.Network->GetNetworkedEntityCount() == 1);
		CHECK(log.Contains("does not have as a networked prefab", LogLevel::Warning));
		CHECK(log.Contains("spawned network ID 5 twice", LogLevel::Warning));
		CHECK(log.Contains("does not have as a networked entity", LogLevel::Warning));

		// A position far beyond any world (enough to overflow a kinematic body): malformed.
		NetworkTransformState far;
		far.Mask = NetworkTransformState::HasPosition;
		far.Position = glm::vec3(1e20f, 0.0f, 0.0f);
		const std::vector<SnapshotEntry> entries = { SnapshotEntry{ 5, far } };
		for (const std::vector<uint8_t>& packet : EncodeSnapshotPackets(1, entries))
			REQUIRE(server->Send(connection, static_cast<uint8_t>(NetworkChannel::Snapshots), packet, false));
		client.Step();
		CHECK(client.Network->GetRole() == NetworkRole::Offline);
		CHECK(client.Network->GetLastDisconnectReason() == NetworkDisconnectReason::MalformedData);
		client.Step();
		CHECK(client.Network->GetNetworkedEntityCount() == 0);
	}
}
