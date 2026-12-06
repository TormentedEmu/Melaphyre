#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Networking/NetworkTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Networking/NetworkComponents.h"
#include "Melaphyre/Networking/NetworkInterpolation.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Replication between two running scenes in one process, a server and a client talking over UDP on
// 127.0.0.1 (Docs/Design/Networking.md §6): frames are stepped in lockstep with bounded counts, and each
// network tick may wait up to 1 ms for a datagram instead of spinning. Nothing sleeps.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr float FrameTime = 1.0f / 60.0f;
	constexpr int MaxFrames = 600;

	struct ReceivedMessage
	{
		NetworkPeerId Peer = 0;
		std::string Name;
		Value Data;
		entt::entity Target = entt::null;
	};

	class RecordingHandler final : public INetworkEventHandler
	{
	public:
		void OnPeerConnected(NetworkPeerId peer) override { Connected.push_back(peer); }
		void OnPeerDisconnected(NetworkPeerId peer, NetworkDisconnectReason reason) override { Disconnected.push_back({ peer, reason }); }
		void OnNetworkMessage(NetworkPeerId peer, const std::string& name, const Value& data, entt::entity target) override { Messages.push_back({ peer, name, data, target }); }

		std::vector<NetworkPeerId> Connected;
		std::vector<std::pair<NetworkPeerId, NetworkDisconnectReason>> Disconnected;
		std::vector<ReceivedMessage> Messages;
	};

	// A networked prefab: NetworkIdentity, NetworkTransform and a dynamic rigidbody without gravity.
	struct NetworkPrefab
	{
		Ref<Prefab> Asset;
		AssetHandle Handle = 0;

		NetworkPrefab()
		{
			Ref<Scene> source = CreateRef<Scene>("Prefab Source");
			Entity ball = source->CreateEntity("Ball");
			ball.AddComponent<NetworkIdentityComponent>();
			ball.AddComponent<NetworkTransformComponent>().SyncScale = true;
			RigidbodyComponent& body = ball.AddComponent<RigidbodyComponent>();
			body.UseGravity = false;
			body.Interpolate = false;
			ball.AddComponent<SphereColliderComponent>();
			Asset = Prefab::CreateFromEntity(ball);
			Handle = AssetManager::AddMemoryAsset(Asset);
		}

		~NetworkPrefab()
		{
			AssetManager::RemoveMemoryAsset(Handle);
		}
	};

	// A scene with the given entities, running.
	Ref<Scene> MakeRunningScene(const std::string& name, const std::function<void(Scene&)>& populate = {})
	{
		Ref<Scene> scene = CreateRef<Scene>(name);
		if (populate)
			populate(*scene);
		scene->OnRuntimeStart();
		NetworkSystem* network = NetworkSystem::Get(*scene);
		REQUIRE(network);
		network->SetPollWait(1);
		return scene;
	}

	struct Pair
	{
		Ref<Scene> ServerScene;
		Ref<Scene> ClientScene;
		NetworkSystem* Server = nullptr;
		NetworkSystem* Client = nullptr;
		RecordingHandler ServerEvents;
		RecordingHandler ClientEvents;
		uint16_t Port = 0;

		explicit Pair(const std::function<void(Scene&)>& populate = {}, bool connect = true)
		{
			ServerScene = MakeRunningScene("Server", populate);
			ClientScene = MakeRunningScene("Client", populate);
			Server = NetworkSystem::Get(*ServerScene);
			Client = NetworkSystem::Get(*ClientScene);
			Server->AddEventHandler(ServerEvents);
			Client->AddEventHandler(ClientEvents);
			Result<uint16_t> port = Server->StartServer("127.0.0.1", 0, 4, false);
			REQUIRE_MESSAGE(port.IsOk(), (port.IsOk() ? std::string() : port.GetError()));
			Port = *port;
			if (connect)
				Connect();
		}

		~Pair()
		{
			ClientScene->OnRuntimeStop();
			ServerScene->OnRuntimeStop();
		}

		void Connect()
		{
			REQUIRE(Client->Connect("127.0.0.1", Port).IsOk());
			REQUIRE(StepUntil([this]() { return Client->IsConnected(); }));
		}

		void Step()
		{
			ServerScene->OnUpdateRuntime(FrameTime);
			ClientScene->OnUpdateRuntime(FrameTime);
		}

		bool StepUntil(const std::function<bool()>& done)
		{
			return RunUntil(done, [this]() { Step(); }, MaxFrames);
		}

		Entity ClientCopy(uint32_t networkId) const { return Client->FindEntity(networkId); }
	};

	uint32_t NetworkIdOf(Entity entity)
	{
		return entity.GetComponent<NetworkIdentityComponent>().NetworkId;
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-3f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance)));
	}

}

TEST_SUITE("Networking")
{
	TEST_CASE("Network interpolation: samples blend between neighbours and hold at the ends")
	{
		TransformBuffer buffer;
		CHECK_FALSE(buffer.Sample(1.0).has_value());
		const uint8_t all = NetworkTransformState::HasPosition | NetworkTransformState::HasRotation | NetworkTransformState::HasScale;
		buffer.Push(TransformSample{ 1.0, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), all });
		buffer.Push(TransformSample{ 2.0, glm::vec3(10.0f, 0.0f, 0.0f), glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(3.0f), all });
		// An older (late) sample changes nothing.
		buffer.Push(TransformSample{ 1.5, glm::vec3(99.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), all });
		CHECK(buffer.GetSize() == 2);
		const TransformSample middle = *buffer.Sample(1.25);
		CHECK(middle.Position.x == doctest::Approx(2.5f));
		CHECK(middle.Scale.x == doctest::Approx(1.5f));
		CHECK(glm::degrees(glm::angle(middle.Rotation)) == doctest::Approx(22.5f).epsilon(0.001));
		CHECK(buffer.Sample(0.0)->Position.x == 0.0f);
		CHECK(buffer.Sample(5.0)->Position.x == 10.0f);
		CHECK(buffer.GetNewest()->Time == 2.0);
		// A value only one side has is not blended: the newer sample's stands.
		buffer.Push(TransformSample{ 3.0, glm::vec3(20.0f, 0.0f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), NetworkTransformState::HasPosition });
		const TransformSample partial = *buffer.Sample(2.5);
		CHECK(partial.Position.x == doctest::Approx(15.0f));
		CHECK(partial.Mask == NetworkTransformState::HasPosition);
		// The oldest samples go when the buffer is full.
		for (int i = 0; i < 40; i++)
			buffer.Push(TransformSample{ 10.0 + i, glm::vec3(static_cast<float>(i)), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), all });
		CHECK(buffer.GetSize() == TransformBuffer::Capacity);
		CHECK(buffer.Sample(0.0)->Time == 10.0 + 40 - TransformBuffer::Capacity);
	}

	TEST_CASE("Network interpolation: the clock follows the server's times and jumps when far off")
	{
		NetworkClock clock;
		CHECK_FALSE(clock.HasTime());
		clock.OnServerTime(100.0, 5.0);
		CHECK(clock.GetServerTime(5.0) == doctest::Approx(100.0));
		CHECK(clock.GetServerTime(6.0) == doctest::Approx(101.0));
		// A snapshot 0.05 s late moves the estimate by a tenth of that.
		clock.OnServerTime(101.0, 6.05);
		CHECK(clock.GetServerTime(6.05) == doctest::Approx(101.045));
		// Far off: a jump.
		clock.OnServerTime(500.0, 7.0);
		CHECK(clock.GetServerTime(7.0) == doctest::Approx(500.0));
		clock.Reset();
		CHECK_FALSE(clock.HasTime());
	}

	TEST_CASE("Network replication: spawns reach the client, follow the server and despawn")
	{
		NetworkPrefab prefab;
		Pair pair;
		CHECK(pair.ClientEvents.Connected == std::vector<NetworkPeerId>{ 0 });
		CHECK(pair.ServerEvents.Connected == std::vector<NetworkPeerId>{ 1 });
		CHECK(pair.Client->GetLocalPeer() == 1u);
		CHECK(pair.Client->GetStateName() == "Client");
		CHECK(pair.Server->GetStateName() == "Server");

		Result<Entity> spawned = pair.Server->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(1.0f, 2.0f, 3.0f), glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f)), 1);
		REQUIRE_MESSAGE(spawned.IsOk(), (spawned.IsOk() ? std::string() : spawned.GetError()));
		Entity ball = *spawned;
		const uint32_t id = NetworkIdOf(ball);
		CHECK(id != 0);
		CHECK(ball.GetComponent<NetworkIdentityComponent>().Owner == 1);
		REQUIRE(pair.StepUntil([&]() { return static_cast<bool>(pair.ClientCopy(id)); }));
		Entity copy = pair.ClientCopy(id);
		const UUID copyId = copy.GetUUID();
		CHECK(copyId != ball.GetUUID());
		CHECK(Near(copy.GetTransform().Translation, glm::vec3(1.0f, 2.0f, 3.0f)));
		CHECK(copy.GetComponent<NetworkIdentityComponent>().Owner == 1);
		CHECK(pair.Client->IsOwner(copy));
		CHECK_FALSE(pair.Server->IsOwner(ball));
		// The client's copy never simulates: the server moves it.
		CHECK(copy.GetComponent<RigidbodyComponent>().IsKinematic);
		CHECK_FALSE(ball.GetComponent<RigidbodyComponent>().IsKinematic);

		// The server moves it; the client's copy converges on the new place, interpolated.
		ball.GetTransform().Translation = glm::vec3(5.0f, 2.0f, 3.0f);
		ball.GetTransform().Scale = glm::vec3(2.0f);
		REQUIRE(pair.StepUntil([&]() { return Near(pair.ClientCopy(id).GetTransform().Translation, glm::vec3(5.0f, 2.0f, 3.0f)); }));
		CHECK(Near(pair.ClientCopy(id).GetTransform().Scale, glm::vec3(2.0f)));
		const std::optional<NetworkPeerStats> stats = pair.Server->GetStats(1);
		REQUIRE(stats);
		CHECK(stats->BytesSent > 0);

		// Destroying it on the server despawns it everywhere.
		pair.ServerScene->DestroyEntity(ball);
		REQUIRE(pair.StepUntil([&]() { return pair.Client->GetNetworkedEntityCount() == 0; }));
		pair.Step();
		CHECK_FALSE(pair.ClientScene->GetEntityByUUID(copyId));
		CHECK(pair.Server->GetNetworkedEntityCount() == 0);
	}

	TEST_CASE("Network replication: a late client gets the world, bound scene entities and references")
	{
		NetworkPrefab prefab;
		// Both sides load the same scene: a door and a pickup with network identities.
		const auto populate = [](Scene& scene) {
			scene.CreateEntityWithUUID(UUID(7001), "Door").AddComponent<NetworkIdentityComponent>();
			scene.CreateEntityWithUUID(UUID(7002), "Pickup").AddComponent<NetworkIdentityComponent>();
			scene.CreateEntityWithUUID(UUID(7003), "Decoration");
		};
		Pair pair(populate, false);
		Entity door = pair.ServerScene->GetEntityByUUID(UUID(7001));
		CHECK(NetworkIdOf(door) != 0);
		// Before the client joins, the server moves the door, takes the pickup and spawns a ball.
		door.GetTransform().Translation = glm::vec3(0.0f, 3.0f, 0.0f);
		pair.ServerScene->DestroyEntity(pair.ServerScene->GetEntityByUUID(UUID(7002)));
		Result<Entity> ball = pair.Server->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(4.0f, 0.0f, 0.0f), std::nullopt, ServerPeerId);
		REQUIRE(ball.IsOk());
		pair.Step();

		pair.Connect();
		Entity clientDoor = pair.ClientScene->GetEntityByUUID(UUID(7001));
		REQUIRE(clientDoor);
		CHECK(NetworkIdOf(clientDoor) == NetworkIdOf(door));
		CHECK(Near(clientDoor.GetTransform().Translation, glm::vec3(0.0f, 3.0f, 0.0f)));
		pair.Step();
		CHECK_FALSE(pair.ClientScene->GetEntityByUUID(UUID(7002)));
		CHECK(pair.ClientScene->GetEntityByUUID(UUID(7003)));
		Entity clientBall = pair.ClientCopy(NetworkIdOf(*ball));
		REQUIRE(clientBall);
		CHECK(Near(clientBall.GetTransform().Translation, glm::vec3(4.0f, 0.0f, 0.0f)));
		CHECK_FALSE(pair.Client->IsOwner(clientBall));

		// Entity references travel as network IDs and arrive as the receiver's own entities.
		REQUIRE(pair.Server->Broadcast("Refs", Value::Array({ Value::Entity(door.GetUUID()), Value::Entity(ball->GetUUID()) }), true).IsOk());
		REQUIRE(pair.StepUntil([&]() { return !pair.ClientEvents.Messages.empty(); }));
		const ReceivedMessage& refs = pair.ClientEvents.Messages.front();
		CHECK(refs.Name == "Refs");
		const bool sceneWide = refs.Target == entt::entity(entt::null);
		CHECK(sceneWide);
		CHECK(refs.Data.GetArray()[0] == Value::Entity(UUID(7001)));
		CHECK(refs.Data.GetArray()[1] == Value::Entity(clientBall.GetUUID()));
		// An entity that is not networked cannot be sent.
		const Result<void> local = pair.Server->Broadcast("Local", Value::Entity(UUID(7003)), true);
		REQUIRE(local.IsError());
		CHECK(local.GetError().find("no network identity") != std::string::npos);
	}

	TEST_CASE("Network replication: entity messages need ownership, checked on both sides")
	{
		NetworkPrefab prefab;
		Pair pair;
		Result<Entity> mine = pair.Server->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(0.0f), std::nullopt, 1);
		Result<Entity> theirs = pair.Server->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(2.0f, 0.0f, 0.0f), std::nullopt, ServerPeerId);
		REQUIRE(mine.IsOk());
		REQUIRE(theirs.IsOk());
		REQUIRE(pair.StepUntil([&]() { return pair.Client->GetNetworkedEntityCount() == 2; }));
		Entity myCopy = pair.ClientCopy(NetworkIdOf(*mine));
		Entity theirCopy = pair.ClientCopy(NetworkIdOf(*theirs));

		REQUIRE(pair.Client->SendEntityMessage(myCopy, NetworkEntityMessageTarget::Server, "Input", Value::Vec2(glm::vec2(1.0f, 0.0f)), false).IsOk());
		REQUIRE(pair.StepUntil([&]() { return !pair.ServerEvents.Messages.empty(); }));
		const ReceivedMessage& input = pair.ServerEvents.Messages.front();
		CHECK(input.Peer == 1);
		CHECK(input.Name == "Input");
		CHECK(input.Target == mine->GetHandle());
		// Refused at the call: the client does not own it, and clients do not send to clients.
		CHECK(pair.Client->SendEntityMessage(theirCopy, NetworkEntityMessageTarget::Server, "Input", Value(), true).IsError());
		CHECK(pair.Client->SendEntityMessage(myCopy, NetworkEntityMessageTarget::Clients, "X", Value(), true).IsError());
		CHECK(pair.Server->SendEntityMessage(*theirs, NetworkEntityMessageTarget::Owner, "X", Value(), true).IsError());
		CHECK(pair.Server->SendEntityMessage(*theirs, NetworkEntityMessageTarget::Server, "X", Value(), true).IsError());

		// The server checks again: a second client speaking for the first one's entity is dropped.
		NetworkSession impostor(CreateUdpTransport());
		NetworkSessionSettings settings;
		settings.GameName = ProjectSettings().Name;
		settings.GameVersion = ProjectSettings().Version;
		if (const Ref<Project>& project = Project::GetActive())
		{
			settings.GameName = project->GetSettings().Name;
			settings.GameVersion = project->GetSettings().Version;
		}
		REQUIRE(impostor.Connect("127.0.0.1", pair.Port, settings).IsOk());
		REQUIRE(pair.StepUntil([&]() {
			impostor.Update(0.0, 1);
			return impostor.IsConnected();
		}));
		LogCapture log;
		REQUIRE(impostor.Send(ServerPeerId, UserMessage{ NetworkIdOf(*mine), "Input", Value::Int(1) }, true).IsOk());
		impostor.Flush();
		REQUIRE(pair.StepUntil([&]() {
			impostor.Update(0.0, 1);
			const std::optional<NetworkPeerStats> stats = pair.Server->GetStats(2);
			return stats && stats->Rejected == 1;
		}));
		CHECK(pair.ServerEvents.Messages.size() == 1);
		CHECK(log.Contains("client 2 sent 'Input' for 'Ball', which peer 1 owns", LogLevel::Warning));

		// The server answers the owner, then gives the entity back to itself.
		REQUIRE(pair.Server->SendEntityMessage(*mine, NetworkEntityMessageTarget::Owner, "Ack", Value::Bool(true), true).IsOk());
		REQUIRE(pair.StepUntil([&]() { return !pair.ClientEvents.Messages.empty(); }));
		CHECK(pair.ClientEvents.Messages.front().Target == myCopy.GetHandle());
		REQUIRE(pair.Server->SetOwner(*mine, ServerPeerId).IsOk());
		REQUIRE(pair.StepUntil([&]() { return !pair.Client->IsOwner(myCopy); }));
		CHECK(pair.Server->SetOwner(*mine, 9).IsError());
		impostor.Stop(NetworkDisconnectReason::Disconnected);
	}

	TEST_CASE("Network replication: handshake deadlines run on real time, not game time")
	{
		// The editor steps frames back to back (play.wait): game time then races ahead of a process that is
		// still answering. A connection that sent no Hello is dropped after 5 real seconds, not 5 game seconds.
		Pair pair({}, false);
		double now = 100.0;
		pair.Server->SetSessionClock([&now]() { return now; });
		Scope<NetworkTransport> raw = CreateUdpTransport();
		REQUIRE(raw->Connect("127.0.0.1", pair.Port, NetworkProtocolVersion, TransportLimits()).IsOk());
		bool connected = false;
		bool dropped = false;
		const auto pump = [&]() {
			while (std::optional<TransportEvent> event = raw->Poll(1))
			{
				connected = connected || event->Type == TransportEventType::Connected;
				dropped = dropped || (event->Type == TransportEventType::Disconnected && event->Data == static_cast<uint32_t>(NetworkDisconnectReason::HandshakeTimeout));
			}
		};
		REQUIRE(RunUntil([&]() { return connected; }, [&]() { pair.ServerScene->OnUpdateRuntime(FrameTime); pump(); }, MaxFrames));

		// A minute of game time in a few frames: still pending.
		for (int i = 0; i < 6; i++)
		{
			pair.ServerScene->OnUpdateRuntime(10.0f);
			pump();
		}
		CHECK_FALSE(dropped);
		LogCapture log;
		now += 5.5;
		CHECK(RunUntil([&]() { return dropped; }, [&]() { pair.ServerScene->OnUpdateRuntime(FrameTime); pump(); }, MaxFrames));
		CHECK(log.Contains("sent no valid Hello within 5 s", LogLevel::Warning));
		raw->Close();
	}

	TEST_CASE("Network replication: what a leaving client owned is destroyed or returned to the server")
	{
		NetworkPrefab prefab;
		Pair pair;
		Result<Entity> doomed = pair.Server->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(0.0f), std::nullopt, 1);
		Result<Entity> kept = pair.Server->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(1.0f, 0.0f, 0.0f), std::nullopt, 1);
		REQUIRE(doomed.IsOk());
		REQUIRE(kept.IsOk());
		kept->GetComponent<NetworkIdentityComponent>().DestroyWithOwner = false;
		const UUID doomedId = doomed->GetUUID();
		REQUIRE(pair.StepUntil([&]() { return pair.Client->GetNetworkedEntityCount() == 2; }));

		pair.Client->Disconnect();
		CHECK(pair.Client->GetStateName() == "Offline");
		// The client's copies went with its session.
		pair.Step();
		CHECK(pair.Client->GetNetworkedEntityCount() == 0);
		REQUIRE(pair.StepUntil([&]() { return !pair.ServerEvents.Disconnected.empty(); }));
		CHECK(pair.ServerEvents.Disconnected.front() == std::make_pair(NetworkPeerId(1), NetworkDisconnectReason::Disconnected));
		pair.Step();
		CHECK_FALSE(pair.ServerScene->GetEntityByUUID(doomedId));
		CHECK(kept->GetComponent<NetworkIdentityComponent>().Owner == ServerPeerId);
		CHECK(pair.Server->GetNetworkedEntityCount() == 1);
	}

	TEST_CASE("Network replication: a server shutdown ends the client's session with its reason")
	{
		NetworkPrefab prefab;
		Pair pair;
		REQUIRE(pair.Server->Spawn(*prefab.Asset, prefab.Handle, glm::vec3(0.0f), std::nullopt, 1).IsOk());
		REQUIRE(pair.StepUntil([&]() { return pair.Client->GetNetworkedEntityCount() == 1; }));
		CHECK(pair.Client->HasEverConnected());
		pair.Server->Disconnect();
		CHECK(pair.Server->GetLastDisconnectReason() == NetworkDisconnectReason::Disconnected);
		REQUIRE(pair.StepUntil([&]() { return !pair.ClientEvents.Disconnected.empty(); }));
		CHECK(pair.ClientEvents.Disconnected.front() == std::make_pair(ServerPeerId, NetworkDisconnectReason::ServerShutdown));
		CHECK(pair.Client->GetLastDisconnectReason() == NetworkDisconnectReason::ServerShutdown);
		CHECK(pair.Client->GetStateName() == "Offline");
		pair.Step();
		CHECK(pair.Client->GetNetworkedEntityCount() == 0);
		// The scene can serve again.
		CHECK(pair.Server->StartServer("127.0.0.1", 0, 2, false).IsOk());
	}

	TEST_CASE("Network replication: wrong roles and bad arguments are errors at the call")
	{
		NetworkPrefab prefab;
		Pair pair;
		CHECK(pair.Client->Spawn(*prefab.Asset, prefab.Handle, std::nullopt, std::nullopt, 0).IsError());
		CHECK(pair.Server->Spawn(*prefab.Asset, prefab.Handle, std::nullopt, std::nullopt, 5).IsError());
		CHECK(pair.Server->StartServer("127.0.0.1", 0, 4, false).IsError());
		CHECK(pair.Client->Connect("127.0.0.1", pair.Port).IsError());
		CHECK(pair.Server->Kick(42).IsError());

		Ref<Scene> source = CreateRef<Scene>("Plain");
		Ref<Prefab> plain = Prefab::CreateFromEntity(source->CreateEntity("Plain"));
		const Result<Entity> notNetworked = pair.Server->Spawn(*plain, UUID(5), std::nullopt, std::nullopt, 0);
		REQUIRE(notNetworked.IsError());
		CHECK(notNetworked.GetError().find("no NetworkIdentity") != std::string::npos);

		Ref<Scene> idle = MakeRunningScene("Idle");
		NetworkSystem* offline = NetworkSystem::Get(*idle);
		CHECK(offline->GetStateName() == "Offline");
		CHECK(offline->Send(0, "X", Value(), true).IsError());
		CHECK(offline->StartServer("localhost", 0, 4, false).IsError());
		CHECK(offline->StartServer("127.0.0.1", 0, 0, false).IsError());
		CHECK(offline->Connect("", 7777).IsError());
		CHECK(offline->Connect("127.0.0.1", 0).IsError());
		NetworkSettings settings;
		settings.SendRate = 500;
		CHECK(offline->SetSettings(settings).IsError());
		idle->OnRuntimeStop();
		CHECK(NetworkSystem::Get(*idle) == nullptr);
	}

	TEST_CASE("Network replication: a host's local client is peer 0 and owns what the host spawns for itself")
	{
		NetworkPrefab prefab;
		Ref<Scene> scene = MakeRunningScene("Host");
		NetworkSystem* host = NetworkSystem::Get(*scene);
		RecordingHandler events;
		host->AddEventHandler(events);
		REQUIRE(host->StartServer("127.0.0.1", 0, 4, true).IsOk());
		CHECK(host->IsHost());
		CHECK(host->IsServer());
		CHECK(host->IsClient());
		CHECK(host->GetStateName() == "Host");
		scene->OnUpdateRuntime(FrameTime);
		CHECK(events.Connected == std::vector<NetworkPeerId>{ 0 });
		Result<Entity> player = host->Spawn(*prefab.Asset, prefab.Handle, std::nullopt, std::nullopt, ServerPeerId);
		REQUIRE(player.IsOk());
		CHECK(host->IsOwner(*player));
		// The local client speaks to its server, which hears it from peer 0 at the next tick.
		REQUIRE(host->SendEntityMessage(*player, NetworkEntityMessageTarget::Server, "Jump", Value(), true).IsOk());
		REQUIRE(host->SendEntityMessage(*player, NetworkEntityMessageTarget::Clients, "Jumped", Value(), true).IsOk());
		scene->OnUpdateRuntime(FrameTime);
		REQUIRE(events.Messages.size() == 2);
		CHECK(events.Messages[0].Peer == ServerPeerId);
		CHECK(events.Messages[0].Target == player->GetHandle());
		CHECK(events.Messages[1].Name == "Jumped");
		host->RemoveEventHandler(events);
		scene->OnRuntimeStop();
	}
}
