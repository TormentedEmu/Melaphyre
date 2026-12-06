#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Networking/NetworkProtocol.h"
#include "Melaphyre/Networking/NetworkTransport.h"
#include "Melaphyre/Reflection/Value.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	enum class NetworkRole : uint8_t
	{
		Offline = 0,
		Server, // a dedicated server
		Host,   // a server with a local client in the same process (a listen server)
		Client
	};

	// "Offline", "Server", "Host", "Client".
	std::string_view NetworkRoleName(NetworkRole role);

	// What a session needs to know about the game and its limits (from the project's Network settings).
	struct NetworkSessionSettings
	{
		std::string GameName;    // Hello: a client of another game is refused
		std::string GameVersion; // Hello: a client of another version is refused
		uint32_t MaxClients = 16;
		uint32_t TickRate = 60;
		uint32_t SendRate = 30;
		uint32_t TimeoutSeconds = 10;
		uint32_t MaxMessageSize = 16 * 1024;
		uint32_t MaxMessagesPerSecond = 240;
		double HandshakeTimeout = 5.0; // seconds a new connection has to send a valid Hello
	};

	struct NetworkPeerStats
	{
		uint32_t RoundTripTime = 0; // milliseconds (0 for the host's own client)
		float PacketLoss = 0.0f;    // 0 to 1
		uint64_t BytesSent = 0;
		uint64_t BytesReceived = 0;
		uint64_t MessagesSent = 0;     // packets of every kind
		uint64_t MessagesReceived = 0;
		uint64_t Rejected = 0;         // user messages dropped (another peer's entity, unknown entity)
	};

	enum class NetworkSessionEventType : uint8_t
	{
		PeerConnected = 0, // servers: a client finished its handshake (CompleteJoin it); clients: the server's Ready
		PeerDisconnected,
		Message,
		// Clients only, in the order the server sent them:
		Welcome,
		Spawn,
		Bind,
		Despawn,
		Owner,
		Snapshot
	};

	// One thing that happened. Reason is set for PeerDisconnected, Message (its Data decoded) for Message,
	// Owner for Owner and Despawn (Owner.NetworkId), and the message of the same name for the others.
	struct NetworkSessionEvent
	{
		NetworkSessionEventType Type = NetworkSessionEventType::Message;
		NetworkPeerId Peer = ServerPeerId;
		NetworkDisconnectReason Reason = NetworkDisconnectReason::None;
		UserMessage Message;
		WelcomeMessage Welcome;
		SpawnMessage Spawn;
		BindMessage Bind;
		OwnerMessage Owner;
		SnapshotMessage Snapshot;
	};

	// Roles, the handshake, the peer table, limits and statistics of one networked game, without a scene
	// (Docs/Design/Networking.md §3.2, §4, §7). The NetworkSystem drives it; tests drive it directly over a
	// MemoryTransport. Time is passed in (seconds of game time), so timeouts and rate limits are
	// deterministic. Main thread only.
	class NetworkSession
	{
	public:
		// Waits at most this long for peers to acknowledge a graceful Stop().
		static constexpr uint32_t DefaultStopWaitMilliseconds = 250;
		// Transport events handled per Update(): a flood cannot stall a frame.
		static constexpr size_t MaxEventsPerUpdate = 4096;
		// Connections beyond MaxClients the transport accepts, so a full server can say why it refuses.
		static constexpr uint32_t SpareConnections = 4;

		explicit NetworkSession(Scope<NetworkTransport> transport);
		~NetworkSession();

		NetworkSession(const NetworkSession&) = delete;
		NetworkSession& operator=(const NetworkSession&) = delete;

		// Listens on address:port (0: an ephemeral port); returns the bound port. A host's local client
		// (peer 0) connects at the next Update().
		Result<uint16_t> StartServer(const std::string& address, uint16_t port, const NetworkSessionSettings& settings, bool host);
		// Starts connecting; PeerConnected (peer 0) or PeerDisconnected follows from Update().
		Result<void> Connect(const std::string& address, uint16_t port, const NetworkSessionSettings& settings);
		// Ends the role: remote peers are told `reason` (waiting up to `waitMilliseconds` for their
		// acknowledgements). No events are reported for it.
		void Stop(NetworkDisconnectReason reason, uint32_t waitMilliseconds = DefaultStopWaitMilliseconds);

		NetworkRole GetRole() const { return m_Role; }
		bool IsServer() const { return m_Role == NetworkRole::Server || m_Role == NetworkRole::Host; }
		bool IsClient() const { return m_Role == NetworkRole::Client || m_Role == NetworkRole::Host; }
		bool IsOffline() const { return m_Role == NetworkRole::Offline; }
		// A server listens; a client finished joining (the server's Ready arrived).
		bool IsConnected() const;
		// 0 on servers and hosts; the ID the server assigned once a client is welcomed; nullopt otherwise.
		std::optional<NetworkPeerId> GetLocalPeer() const;
		uint16_t GetPort() const;
		const NetworkSessionSettings& GetSettings() const { return m_Settings; }
		// The server's tick and send rates (clients learn them from Welcome).
		uint32_t GetTickRate() const { return m_TickRate; }
		uint32_t GetSendRate() const { return m_SendRate; }
		// Servers: the network tick that Welcome reports to joining clients.
		void SetTick(uint64_t tick) { m_Tick = tick; }
		// Tests: the next peer ID a server tries (wrap-around tests).
		void SetNextPeerId(NetworkPeerId next) { m_NextPeerId = next; }

		// Servers: the connected clients in ascending order (0 first on a host); clients: {0} once connected.
		std::vector<NetworkPeerId> GetPeers() const;
		bool IsPeerConnected(NetworkPeerId peer) const;
		std::optional<NetworkPeerStats> GetStats(NetworkPeerId peer) const;
		void RecordRejected(NetworkPeerId peer);

		void SetEntityMapper(const INetworkEntityMapper* entities) { m_Entities = entities; }
		NetworkValueLimits GetValueLimits() const;

		// A user message. Servers send to a connected client (or 0, the host's local client); clients send to
		// 0, the server (a host's local client delivers locally). Fails for the wrong role, an unknown peer, a
		// value that cannot be encoded or a message larger than MaxMessageSize.
		Result<void> Send(NetworkPeerId peer, const UserMessage& message, bool reliable);
		// Servers: to every connected client, and to a host's local client.
		Result<void> Broadcast(const UserMessage& message, bool reliable);
		// Ends a client's connection (servers); PeerDisconnected follows from this call's caller's view at once.
		Result<void> Kick(NetworkPeerId peer, NetworkDisconnectReason reason = NetworkDisconnectReason::Kicked);

		// --- Servers: the replication messages the NetworkSystem sends ---------------------------------
		// To one joining or connected client (`peer` != 0).
		void SendSpawn(NetworkPeerId peer, const SpawnMessage& message);
		void SendBind(NetworkPeerId peer, const BindMessage& message);
		// Ends a client's join: Ready goes out and the client counts as connected.
		void CompleteJoin(NetworkPeerId peer);
		// To every connected client.
		void BroadcastSpawn(const SpawnMessage& message);
		void BroadcastDespawn(uint32_t networkId);
		void BroadcastOwner(const OwnerMessage& message);
		void BroadcastSnapshot(const std::vector<std::vector<uint8_t>>& packets);

		// Handles what arrived (at most MaxEventsPerUpdate transport events, the first poll waiting up to
		// `waitMilliseconds`), checks handshake timeouts and returns the events in arrival order. `now` is
		// a monotonic time in seconds for handshake deadlines and rate limits (NetworkSystem: real time).
		std::vector<NetworkSessionEvent> Update(double now, uint32_t waitMilliseconds = 0);
		void Flush();
		// Keeps the connections alive between updates (NetworkTransport::KeepAlive); events wait for the
		// next Update.
		void KeepAlive();
	private:
		enum class PeerState : uint8_t
		{
			Pending = 0,  // connected, no valid Hello yet
			Joining,      // welcomed; the world is being sent
			Connected,
			Disconnecting // dropped by us; the transport's Disconnected is ignored
		};

		struct RemotePeer
		{
			TransportConnection Connection = NoTransportConnection;
			NetworkPeerId Id = 0; // assigned when its Hello is accepted
			PeerState State = PeerState::Pending;
			double HandshakeDeadline = 0.0;
			double Tokens = 0.0;    // rate limit (messages)
			double LastRefill = 0.0;
			NetworkPeerStats Stats;
		};

		void Reset();
		TransportLimits MakeLimits() const;
		RemotePeer* FindPeer(NetworkPeerId peer);
		const RemotePeer* FindPeer(NetworkPeerId peer) const;
		bool SendPacket(RemotePeer& peer, NetworkChannel channel, const std::vector<uint8_t>& data, bool reliable);
		void SendToConnected(NetworkChannel channel, const std::vector<uint8_t>& data, bool reliable);
		// Drops a remote peer (servers) with `reason`; reports PeerDisconnected when scripts knew it.
		void DropPeer(RemotePeer& peer, NetworkDisconnectReason reason, std::vector<NetworkSessionEvent>& events);
		void ReportMalformed(RemotePeer& peer, std::string_view what, std::vector<NetworkSessionEvent>& events);
		void HandleServerEvent(TransportEvent& event, double now, std::vector<NetworkSessionEvent>& events);
		void HandleServerPacket(RemotePeer& peer, const TransportEvent& event, double now, std::vector<NetworkSessionEvent>& events);
		void HandleHello(RemotePeer& peer, NetworkReader& reader, std::vector<NetworkSessionEvent>& events);
		void HandleClientEvent(TransportEvent& event, std::vector<NetworkSessionEvent>& events);
		void HandleClientPacket(const TransportEvent& event, std::vector<NetworkSessionEvent>& events);
		// The client lost its server: reports it and goes offline.
		void EndClientSession(NetworkDisconnectReason reason, std::vector<NetworkSessionEvent>& events);
		Result<std::vector<uint8_t>> EncodeMessage(const UserMessage& message) const;
	private:
		Scope<NetworkTransport> m_Transport;
		NetworkRole m_Role = NetworkRole::Offline;
		NetworkSessionSettings m_Settings;
		const INetworkEntityMapper* m_Entities = nullptr;
		std::unordered_map<TransportConnection, RemotePeer> m_Remote; // servers: every connection
		std::map<NetworkPeerId, TransportConnection> m_PeerConnections; // accepted peers, in ID order
		NetworkPeerId m_NextPeerId = 1;
		std::vector<NetworkSessionEvent> m_LocalEvents; // host: deliveries between the server and its local client
		// When the last Update ran, and the burst a client may send: one second, or the whole time since the
		// last Update after a stall (what arrived meanwhile is handled at once).
		std::optional<double> m_LastUpdate;
		double m_BurstSeconds = 1.0;
		// Clients
		RemotePeer m_Server;
		bool m_Welcomed = false;
		bool m_Ready = false;
		std::optional<NetworkPeerId> m_LocalPeer;
		uint32_t m_TickRate = 60;
		uint32_t m_SendRate = 30;
		uint64_t m_Tick = 0;
		uint16_t m_ServerPort = 0;
	};

}
