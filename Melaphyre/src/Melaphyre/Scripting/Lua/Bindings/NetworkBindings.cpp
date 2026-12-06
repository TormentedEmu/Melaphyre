#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"

#include <cstdint>
#include <optional>
#include <string>

// Network: multiplayer sessions of the running scene (Docs/Design/Networking.md §8.1). Behaviours hear
// OnPeerConnected, OnPeerDisconnected, OnNetworkMessage (scene-wide) and OnNetworkEntityMessage (their
// entity's messages) through the ScriptNetworkBridge; entity messages and ownership are NetworkIdentity
// methods.

namespace Melaphyre {

	namespace {

		NetworkSystem& RequireNetwork(lua_State* L, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			NetworkSystem* network = NetworkSystem::Get(scene);
			if (!network)
				ScriptRaise(L, "{}: the scene has no network system", what);
			return *network;
		}

		uint16_t ToPort(lua_State* L, const sol::optional<int64_t>& port, uint32_t fallback, int64_t minimum, std::string_view what)
		{
			const int64_t value = port.value_or(static_cast<int64_t>(fallback));
			if (value < minimum || value > 65535)
				ScriptRaise(L, "{}: the port must be {} to 65535 (got {})", what, minimum, value);
			return static_cast<uint16_t>(value);
		}

		uint32_t ToMaxClients(lua_State* L, const sol::optional<int64_t>& maxClients, uint32_t fallback, std::string_view what)
		{
			const int64_t value = maxClients.value_or(static_cast<int64_t>(fallback));
			if (value < 1 || value > static_cast<int64_t>(NetworkSettings::MaxClientsLimit))
				ScriptRaise(L, "{}: maxClients must be 1 to {} (got {})", what, NetworkSettings::MaxClientsLimit, value);
			return static_cast<uint32_t>(value);
		}

		NetworkPeerId ToPeer(lua_State* L, int64_t peer, std::string_view what)
		{
			if (peer < 0 || peer > static_cast<int64_t>(UINT32_MAX))
				ScriptRaise(L, "{}: {} is not a peer ID (0 = the server)", what, peer);
			return static_cast<NetworkPeerId>(peer);
		}

		// The optional data argument as a Value (nil: none).
		Value ToData(lua_State* L, const sol::stack_object& data, std::string_view what)
		{
			if (lua_isnoneornil(L, data.stack_index()))
				return Value();
			Result<Value> value = LuaValue::ToValue(L, data.stack_index());
			if (value.IsError())
				ScriptRaise(L, "{}: the data cannot be sent: {}", what, value.GetError());
			return std::move(value).GetValue();
		}

		int64_t Start(lua_State* L, const sol::optional<int64_t>& port, const sol::optional<int64_t>& maxClients, const sol::optional<std::string>& address, bool host, std::string_view what)
		{
			NetworkSystem& network = RequireNetwork(L, what);
			const NetworkSettings& settings = network.GetSettings();
			Result<uint16_t> bound = network.StartServer(address.value_or(settings.BindAddress), ToPort(L, port, settings.Port, 0, what), ToMaxClients(L, maxClients, settings.MaxClients, what), host);
			if (bound.IsError())
				ScriptRaise(L, "{}: {}", what, bound.GetError());
			return *bound;
		}

		int64_t StartServer(sol::optional<int64_t> port, sol::optional<int64_t> maxClients, sol::optional<std::string> address, sol::this_state state)
		{
			return Start(state, port, maxClients, address, false, "Network.StartServer");
		}

		int64_t StartHost(sol::optional<int64_t> port, sol::optional<int64_t> maxClients, sol::optional<std::string> address, sol::this_state state)
		{
			return Start(state, port, maxClients, address, true, "Network.StartHost");
		}

		void Connect(std::string address, sol::optional<int64_t> port, sol::this_state state)
		{
			constexpr std::string_view what = "Network.Connect";
			NetworkSystem& network = RequireNetwork(state, what);
			if (Result<void> connecting = network.Connect(address, ToPort(state, port, network.GetSettings().Port, 1, what)); connecting.IsError())
				ScriptRaise(state, "{}: {}", what, connecting.GetError());
		}

		void Disconnect(sol::this_state state)
		{
			RequireNetwork(state, "Network.Disconnect").Disconnect();
		}

		void Kick(int64_t peer, sol::this_state state)
		{
			constexpr std::string_view what = "Network.Kick";
			NetworkSystem& network = RequireNetwork(state, what);
			if (Result<void> kicked = network.Kick(ToPeer(state, peer, what)); kicked.IsError())
				ScriptRaise(state, "{}: {}", what, kicked.GetError());
		}

		void Send(int64_t peer, std::string name, sol::stack_object data, sol::optional<bool> reliable, sol::this_state state)
		{
			constexpr std::string_view what = "Network.Send";
			NetworkSystem& network = RequireNetwork(state, what);
			const NetworkPeerId to = ToPeer(state, peer, what);
			if (Result<void> sent = network.Send(to, name, ToData(state, data, what), reliable.value_or(true)); sent.IsError())
				ScriptRaise(state, "{}: {}", what, sent.GetError());
		}

		void Broadcast(std::string name, sol::stack_object data, sol::optional<bool> reliable, sol::this_state state)
		{
			constexpr std::string_view what = "Network.Broadcast";
			NetworkSystem& network = RequireNetwork(state, what);
			if (Result<void> sent = network.Broadcast(name, ToData(state, data, what), reliable.value_or(true)); sent.IsError())
				ScriptRaise(state, "{}: {}", what, sent.GetError());
		}

		LuaEntityRef Spawn(sol::stack_object prefab, sol::optional<glm::vec3> position, sol::optional<glm::quat> rotation, sol::optional<int64_t> owner, sol::this_state state)
		{
			constexpr std::string_view what = "Network.Spawn";
			NetworkSystem& network = RequireNetwork(state, what);
			const AssetHandle handle = ResolvePrefabArgument(state, prefab.stack_index(), what);
			IScriptAssetProvider* assets = LuaContext::From(state).GetAssets();
			Ref<Prefab> asset = assets ? assets->LoadPrefab(handle) : nullptr;
			if (!asset)
				ScriptRaise(state, "{}: prefab {} was not found", what, handle);
			if ((position && !Math::IsFinite(*position)) || (rotation && (!Math::IsFinite(*rotation) || glm::length(*rotation) < 1e-6f)))
				ScriptRaise(state, "{}: the position or rotation is not finite", what);
			const std::optional<glm::vec3> placedPosition = position ? std::optional<glm::vec3>(*position) : std::nullopt;
			const std::optional<glm::quat> placedRotation = rotation ? std::optional<glm::quat>(glm::normalize(*rotation)) : std::nullopt;
			Result<Entity> spawned = network.Spawn(*asset, handle, placedPosition, placedRotation, ToPeer(state, owner.value_or(0), what));
			if (spawned.IsError())
				ScriptRaise(state, "{}: {}", what, spawned.GetError());
			return LuaEntityRef{ spawned->GetHandle() };
		}

		sol::stack_count GetPeers(sol::this_state state)
		{
			const std::vector<NetworkPeerId> peers = RequireNetwork(state, "Network.GetPeers").GetPeers();
			lua_createtable(state, static_cast<int>(peers.size()), 0);
			for (size_t i = 0; i < peers.size(); i++)
			{
				lua_pushinteger(state, static_cast<lua_Integer>(peers[i]));
				lua_rawseti(state, -2, static_cast<lua_Integer>(i + 1));
			}
			return sol::stack_count(1);
		}

		void SetField(lua_State* L, const char* name, lua_Integer value)
		{
			lua_pushinteger(L, value);
			lua_setfield(L, -2, name);
		}

		sol::stack_count GetStats(int64_t peer, sol::this_state state)
		{
			constexpr std::string_view what = "Network.GetStats";
			NetworkSystem& network = RequireNetwork(state, what);
			const std::optional<NetworkPeerStats> stats = network.GetStats(ToPeer(state, peer, what));
			if (!stats)
			{
				lua_pushnil(state);
				return sol::stack_count(1);
			}
			lua_createtable(state, 0, 7);
			SetField(state, "rtt", static_cast<lua_Integer>(stats->RoundTripTime));
			lua_pushnumber(state, static_cast<lua_Number>(stats->PacketLoss));
			lua_setfield(state, -2, "loss");
			SetField(state, "bytesSent", static_cast<lua_Integer>(stats->BytesSent));
			SetField(state, "bytesReceived", static_cast<lua_Integer>(stats->BytesReceived));
			SetField(state, "messagesSent", static_cast<lua_Integer>(stats->MessagesSent));
			SetField(state, "messagesReceived", static_cast<lua_Integer>(stats->MessagesReceived));
			SetField(state, "rejected", static_cast<lua_Integer>(stats->Rejected));
			return sol::stack_count(1);
		}

		std::string GetState(sol::this_state state)
		{
			return std::string(RequireNetwork(state, "Network.state").GetStateName());
		}

		bool IsServer(sol::this_state state)
		{
			return RequireNetwork(state, "Network.isServer").IsServer();
		}

		bool IsClient(sol::this_state state)
		{
			return RequireNetwork(state, "Network.isClient").IsClient();
		}

		bool IsHost(sol::this_state state)
		{
			return RequireNetwork(state, "Network.isHost").IsHost();
		}

		bool IsConnected(sol::this_state state)
		{
			return RequireNetwork(state, "Network.isConnected").IsConnected();
		}

		sol::stack_count GetLocalPeer(sol::this_state state)
		{
			const std::optional<NetworkPeerId> peer = RequireNetwork(state, "Network.localPeer").GetLocalPeer();
			if (peer)
				lua_pushinteger(state, static_cast<lua_Integer>(*peer));
			else
				lua_pushnil(state);
			return sol::stack_count(1);
		}

		int64_t GetPort(sol::this_state state)
		{
			return RequireNetwork(state, "Network.port").GetPort();
		}

		int64_t GetTick(sol::this_state state)
		{
			return static_cast<int64_t>(RequireNetwork(state, "Network.tick").GetTick());
		}

	}

	void RegisterNetworkBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Network", "Multiplayer sessions of the running scene: a server (dedicated or a player's host) and its clients. Behaviours hear OnPeerConnected(peer), OnPeerDisconnected(peer, reason), OnNetworkMessage(peer, name, data) for scene-wide messages (from any peer) and OnNetworkEntityMessage(peer, name, data) for their entity's messages (on the server only from its owner); entity messages and ownership are NetworkIdentity methods.")
			.Function("StartServer", "(port?: integer, maxClients?: integer, address?: string): integer",
				"Listens for clients (defaults: the project's Network settings; port 0 picks a free one) and returns the bound port. Scene-placed NetworkIdentity entities become networked.", &StartServer)
			.Function("StartHost", "(port?: integer, maxClients?: integer, address?: string): integer",
				"Like StartServer, with a local client in this game (a listen server): its scripts get OnPeerConnected(0) at the next network tick.", &StartHost)
			.Function("Connect", "(address: string, port?: integer)",
				"Connects to a server (an IPv4 address or a host name). Asynchronous: OnPeerConnected(0) follows once the server sent its world, or OnPeerDisconnected(0, reason).", &Connect)
			.Function("Disconnect", "()", "Ends the session at once: a server's clients get \"ServerShutdown\", a client's server \"Disconnected\". No callbacks follow on this side.", &Disconnect)
			.Function("Kick", "(peer: integer)", "Servers: disconnects a client (reason \"Kicked\"); OnPeerDisconnected follows here too.", &Kick)
			.Function("Send", "(peer: integer, name: string, data?: any, reliable?: boolean)",
				"Sends a message (OnNetworkMessage on the other side): servers to a client, clients to the server (peer 0). data: nil, booleans, numbers, strings, vectors, colors, networked entities, assets and tables of them. Reliable by default.", &Send)
			.Function("Broadcast", "(name: string, data?: any, reliable?: boolean)", "Servers: sends a message to every client (a host's own client too).", &Broadcast)
			.Function("Spawn", "(prefab: Asset|string, position?: Vec3, rotation?: Quat, owner?: integer): Entity",
				"Servers: instantiates a prefab whose root has a NetworkIdentity and spawns it on every client, owned by `owner` (default 0, the server). Destroy it on the server to despawn it.", &Spawn)
			.Function("GetPeers", "(): integer[]", "Servers: the connected clients' peer IDs (0 first on a host); clients: {0} once connected.", &GetPeers)
			.Function("GetStats", "(peer: integer): NetworkStats|nil", "Statistics of a connection (clients: peer 0, the server); nil for an unknown peer.", &GetStats)
			.Property("state", "string", "\"Offline\", \"Connecting\", \"Client\", \"Server\" or \"Host\".", &GetState)
			.Property("isServer", "boolean", "Whether this side is a server (or a host).", &IsServer)
			.Property("isClient", "boolean", "Whether this side is a client (or a host, which is also its own client).", &IsClient)
			.Property("isHost", "boolean", "Whether this side is a host: a server with a local client.", &IsHost)
			.Property("isConnected", "boolean", "Servers: listening; clients: connected and synchronized with the server.", &IsConnected)
			.Property("localPeer", "integer|nil", "This side's peer ID: 0 on servers and hosts, the ID the server assigned on a connected client, nil otherwise.", &GetLocalPeer)
			.Property("port", "integer", "The port a server listens on, or the port a client connects to; 0 offline.", &GetPort)
			.Property("tick", "integer", "Network ticks since the session started (Network.TickRate per second of unscaled time).", &GetTick);

		binder.GetRegistry().AddType("NetworkStats", LuaApiTypeKind::Table, "Statistics of one connection (Network.GetStats).");
		binder.RecordMember("NetworkStats", "rtt", LuaApiKind::Field, {}, "integer", "Smoothed round-trip time in milliseconds (0 for a host's own client).", true);
		binder.RecordMember("NetworkStats", "loss", LuaApiKind::Field, {}, "number", "Packet loss of reliable packets, 0 to 1.", true);
		binder.RecordMember("NetworkStats", "bytesSent", LuaApiKind::Field, {}, "integer", "Bytes of packets sent to the peer.", true);
		binder.RecordMember("NetworkStats", "bytesReceived", LuaApiKind::Field, {}, "integer", "Bytes of packets received from the peer.", true);
		binder.RecordMember("NetworkStats", "messagesSent", LuaApiKind::Field, {}, "integer", "Packets sent to the peer (every kind).", true);
		binder.RecordMember("NetworkStats", "messagesReceived", LuaApiKind::Field, {}, "integer", "Packets received from the peer.", true);
		binder.RecordMember("NetworkStats", "rejected", LuaApiKind::Field, {}, "integer", "Messages of the peer the server dropped (for an entity it does not own).", true);
	}

}
