#include "mppch.h"
#include "NetworkSession.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Networking/NetworkIds.h"

#include <algorithm>
#include <set>

namespace Melaphyre {

	namespace {

		constexpr size_t PacketOverheadBytes = 1024; // message headers on top of MaxMessageSize
		constexpr size_t MinWaitingDataBytes = 256 * 1024;

		uint32_t ToWire(NetworkDisconnectReason reason)
		{
			return static_cast<uint32_t>(reason);
		}

		std::string_view MessageTypeName(uint8_t type)
		{
			switch (static_cast<NetworkMessageType>(type))
			{
				case NetworkMessageType::Hello: return "Hello";
				case NetworkMessageType::Welcome: return "Welcome";
				case NetworkMessageType::Spawn: return "Spawn";
				case NetworkMessageType::Bind: return "Bind";
				case NetworkMessageType::Despawn: return "Despawn";
				case NetworkMessageType::Owner: return "Owner";
				case NetworkMessageType::Snapshot: return "Snapshot";
				case NetworkMessageType::Message: return "Message";
				case NetworkMessageType::Ready: return "Ready";
			}
			return "unknown";
		}

		// The channel each message type must arrive on (user messages: Reliable or Unreliable).
		bool IsExpectedChannel(NetworkMessageType type, uint8_t channel)
		{
			if (type == NetworkMessageType::Snapshot)
				return channel == static_cast<uint8_t>(NetworkChannel::Snapshots);
			if (type == NetworkMessageType::Message)
				return channel == static_cast<uint8_t>(NetworkChannel::Reliable) || channel == static_cast<uint8_t>(NetworkChannel::Unreliable);
			return channel == static_cast<uint8_t>(NetworkChannel::Reliable);
		}

		NetworkSessionEvent MakeEvent(NetworkSessionEventType type, NetworkPeerId peer)
		{
			NetworkSessionEvent event;
			event.Type = type;
			event.Peer = peer;
			return event;
		}

		NetworkSessionEvent MakeDisconnected(NetworkPeerId peer, NetworkDisconnectReason reason)
		{
			NetworkSessionEvent event = MakeEvent(NetworkSessionEventType::PeerDisconnected, peer);
			event.Reason = reason;
			return event;
		}

	}

	std::string_view NetworkRoleName(NetworkRole role)
	{
		switch (role)
		{
			case NetworkRole::Offline: return "Offline";
			case NetworkRole::Server: return "Server";
			case NetworkRole::Host: return "Host";
			case NetworkRole::Client: return "Client";
		}
		return "Offline";
	}

	NetworkSession::NetworkSession(Scope<NetworkTransport> transport)
		: m_Transport(std::move(transport))
	{
		MP_CORE_ASSERT(m_Transport, "NetworkSession needs a transport");
	}

	NetworkSession::~NetworkSession()
	{
		Stop(NetworkDisconnectReason::ServerShutdown, 0);
	}

	Result<uint16_t> NetworkSession::StartServer(const std::string& address, uint16_t port, const NetworkSessionSettings& settings, bool host)
	{
		if (!IsOffline())
			return Error("the network is already running as a {}", NetworkRoleName(m_Role));
		m_Settings = settings;
		m_Settings.MaxClients = std::max(m_Settings.MaxClients, 1u);
		if (Result<void> listening = m_Transport->Listen(address, port, m_Settings.MaxClients + SpareConnections, MakeLimits()); listening.IsError())
			return Error(listening.GetError());
		m_Role = host ? NetworkRole::Host : NetworkRole::Server;
		m_TickRate = m_Settings.TickRate;
		m_SendRate = m_Settings.SendRate;
		m_LocalPeer = ServerPeerId;
		// The host's own client joins at the next update, like any other.
		if (host)
			m_LocalEvents.push_back(MakeEvent(NetworkSessionEventType::PeerConnected, ServerPeerId));
		MP_CORE_INFO("Network: {} listening on {}:{} (at most {} clients)", host ? "host" : "server", address, m_Transport->GetPort(), m_Settings.MaxClients);
		return m_Transport->GetPort();
	}

	Result<void> NetworkSession::Connect(const std::string& address, uint16_t port, const NetworkSessionSettings& settings)
	{
		if (!IsOffline())
			return Error("the network is already running as a {}", NetworkRoleName(m_Role));
		m_Settings = settings;
		Result<TransportConnection> connection = m_Transport->Connect(address, port, NetworkProtocolVersion, MakeLimits());
		if (connection.IsError())
			return Error(connection.GetError());
		m_Role = NetworkRole::Client;
		m_Server = RemotePeer();
		m_Server.Connection = *connection;
		m_ServerPort = port;
		MP_CORE_INFO("Network: connecting to {}:{}", address, port);
		return {};
	}

	void NetworkSession::Stop(NetworkDisconnectReason reason, uint32_t waitMilliseconds)
	{
		if (IsOffline())
			return;
		// Packets already queued go out before the goodbyes.
		m_Transport->Flush();
		std::set<TransportConnection> open;
		const TransportDisconnect mode = waitMilliseconds > 0 ? TransportDisconnect::AfterQueued : TransportDisconnect::Now;
		if (m_Role == NetworkRole::Client)
		{
			m_Transport->Disconnect(m_Server.Connection, ToWire(NetworkDisconnectReason::Disconnected), mode);
			open.insert(m_Server.Connection);
		}
		else
		{
			for (auto& [connection, peer] : m_Remote)
			{
				if (peer.State == PeerState::Disconnecting)
					continue;
				m_Transport->Disconnect(connection, ToWire(reason), mode);
				open.insert(connection);
			}
		}
		m_Transport->Flush();
		// Wait (bounded) for the other sides to acknowledge, so the reason arrives rather than a timeout.
		const uint64_t deadline = Platform::GetTimeNanoseconds() + static_cast<uint64_t>(waitMilliseconds) * 1'000'000ull;
		while (!open.empty() && waitMilliseconds > 0)
		{
			const uint64_t current = Platform::GetTimeNanoseconds();
			if (current >= deadline)
				break;
			const uint32_t remaining = static_cast<uint32_t>(std::max<uint64_t>(1, (deadline - current) / 1'000'000ull));
			std::optional<TransportEvent> event = m_Transport->Poll(remaining);
			if (event && event->Type == TransportEventType::Disconnected)
				open.erase(event->Connection);
		}
		m_Transport->Close();
		MP_CORE_INFO("Network: {} stopped", NetworkRoleName(m_Role));
		Reset();
	}

	void NetworkSession::Reset()
	{
		m_Role = NetworkRole::Offline;
		m_Remote.clear();
		m_PeerConnections.clear();
		m_NextPeerId = 1;
		m_LocalEvents.clear();
		m_LastUpdate.reset();
		m_BurstSeconds = 1.0;
		m_Server = RemotePeer();
		m_Welcomed = false;
		m_Ready = false;
		m_LocalPeer.reset();
		m_TickRate = m_Settings.TickRate;
		m_SendRate = m_Settings.SendRate;
		m_ServerPort = 0;
	}

	bool NetworkSession::IsConnected() const
	{
		if (m_Role == NetworkRole::Client)
			return m_Ready;
		return IsServer();
	}

	std::optional<NetworkPeerId> NetworkSession::GetLocalPeer() const
	{
		return m_LocalPeer;
	}

	uint16_t NetworkSession::GetPort() const
	{
		if (IsOffline())
			return 0;
		return m_Role == NetworkRole::Client ? m_ServerPort : m_Transport->GetPort();
	}

	std::vector<NetworkPeerId> NetworkSession::GetPeers() const
	{
		std::vector<NetworkPeerId> peers;
		if (m_Role == NetworkRole::Client)
		{
			if (m_Ready)
				peers.push_back(ServerPeerId);
			return peers;
		}
		if (m_Role == NetworkRole::Host)
			peers.push_back(ServerPeerId);
		for (const auto& [id, connection] : m_PeerConnections)
		{
			const auto it = m_Remote.find(connection);
			if (it != m_Remote.end() && it->second.State == PeerState::Connected)
				peers.push_back(id);
		}
		return peers;
	}

	bool NetworkSession::IsPeerConnected(NetworkPeerId peer) const
	{
		if (m_Role == NetworkRole::Client)
			return peer == ServerPeerId && m_Ready;
		if (peer == ServerPeerId)
			return m_Role == NetworkRole::Host;
		const RemotePeer* remote = FindPeer(peer);
		return remote && remote->State == PeerState::Connected;
	}

	std::optional<NetworkPeerStats> NetworkSession::GetStats(NetworkPeerId peer) const
	{
		const RemotePeer* remote = nullptr;
		if (m_Role == NetworkRole::Client)
			remote = peer == ServerPeerId && m_Server.Connection != NoTransportConnection ? &m_Server : nullptr;
		else if (peer == ServerPeerId && m_Role == NetworkRole::Host)
			return NetworkPeerStats();
		else if (peer != ServerPeerId)
			remote = FindPeer(peer);
		if (!remote || remote->State == PeerState::Disconnecting)
			return std::nullopt;
		NetworkPeerStats stats = remote->Stats;
		if (std::optional<TransportStatistics> transport = m_Transport->GetStatistics(remote->Connection))
		{
			stats.RoundTripTime = transport->RoundTripTime;
			stats.PacketLoss = transport->PacketLoss;
		}
		return stats;
	}

	void NetworkSession::RecordRejected(NetworkPeerId peer)
	{
		if (RemotePeer* remote = FindPeer(peer))
			remote->Stats.Rejected++;
	}

	NetworkValueLimits NetworkSession::GetValueLimits() const
	{
		NetworkValueLimits limits;
		limits.MaxStringLength = m_Settings.MaxMessageSize;
		return limits;
	}

	TransportLimits NetworkSession::MakeLimits() const
	{
		TransportLimits limits;
		limits.MaxPacketSize = static_cast<size_t>(m_Settings.MaxMessageSize) + PacketOverheadBytes;
		limits.MaxWaitingData = std::max(limits.MaxPacketSize * 4, MinWaitingDataBytes);
		limits.TimeoutMilliseconds = m_Settings.TimeoutSeconds * 1000;
		limits.ChannelCount = NetworkChannelCount;
		return limits;
	}

	NetworkSession::RemotePeer* NetworkSession::FindPeer(NetworkPeerId peer)
	{
		if (m_Role == NetworkRole::Client)
			return peer == ServerPeerId ? &m_Server : nullptr;
		const auto connection = m_PeerConnections.find(peer);
		if (connection == m_PeerConnections.end())
			return nullptr;
		const auto it = m_Remote.find(connection->second);
		return it == m_Remote.end() ? nullptr : &it->second;
	}

	const NetworkSession::RemotePeer* NetworkSession::FindPeer(NetworkPeerId peer) const
	{
		return const_cast<NetworkSession*>(this)->FindPeer(peer);
	}

	Result<std::vector<uint8_t>> NetworkSession::EncodeMessage(const UserMessage& message) const
	{
		NetworkWriter writer;
		if (Result<void> encoded = EncodeUserMessage(writer, message, m_Entities, GetValueLimits()); encoded.IsError())
			return Error(encoded.GetError());
		if (writer.GetSize() > m_Settings.MaxMessageSize)
			return Error("the message is {} bytes, more than Network.MaxMessageSize ({})", writer.GetSize(), m_Settings.MaxMessageSize);
		return writer.GetData();
	}

	bool NetworkSession::SendPacket(RemotePeer& peer, NetworkChannel channel, const std::vector<uint8_t>& data, bool reliable)
	{
		if (!m_Transport->Send(peer.Connection, static_cast<uint8_t>(channel), data, reliable))
			return false;
		peer.Stats.MessagesSent++;
		peer.Stats.BytesSent += data.size();
		return true;
	}

	void NetworkSession::SendToConnected(NetworkChannel channel, const std::vector<uint8_t>& data, bool reliable)
	{
		for (auto& [connection, peer] : m_Remote)
		{
			if (peer.State == PeerState::Connected)
				SendPacket(peer, channel, data, reliable);
		}
	}

	Result<void> NetworkSession::Send(NetworkPeerId peer, const UserMessage& message, bool reliable)
	{
		if (IsOffline())
			return Error("the network is not running");
		if (m_Role == NetworkRole::Client && peer != ServerPeerId)
			return Error("a client sends to the server only (peer 0), not to peer {}", peer);
		if (m_Role == NetworkRole::Server && peer == ServerPeerId)
			return Error("peer 0 is this server itself");
		Result<std::vector<uint8_t>> encoded = EncodeMessage(message);
		if (encoded.IsError())
			return Error(encoded.GetError());
		if (m_Role == NetworkRole::Host && peer == ServerPeerId)
		{
			// Between the host's server and its own client: delivered at the next update.
			NetworkSessionEvent event = MakeEvent(NetworkSessionEventType::Message, ServerPeerId);
			event.Message = message;
			m_LocalEvents.push_back(std::move(event));
			return {};
		}
		RemotePeer* remote = FindPeer(peer);
		const bool connected = m_Role == NetworkRole::Client ? m_Ready : remote && remote->State == PeerState::Connected;
		if (!remote || !connected)
		{
			if (m_Role == NetworkRole::Client)
				return Error("the client is not connected yet");
			return Error("there is no connected peer {}", peer);
		}
		const NetworkChannel channel = reliable ? NetworkChannel::Reliable : NetworkChannel::Unreliable;
		if (!SendPacket(*remote, channel, *encoded, reliable))
			return Error("the message to peer {} could not be queued", peer);
		return {};
	}

	Result<void> NetworkSession::Broadcast(const UserMessage& message, bool reliable)
	{
		if (!IsServer())
			return Error("only a server broadcasts (this side is {})", NetworkRoleName(m_Role));
		Result<std::vector<uint8_t>> encoded = EncodeMessage(message);
		if (encoded.IsError())
			return Error(encoded.GetError());
		SendToConnected(reliable ? NetworkChannel::Reliable : NetworkChannel::Unreliable, *encoded, reliable);
		if (m_Role == NetworkRole::Host)
		{
			NetworkSessionEvent event = MakeEvent(NetworkSessionEventType::Message, ServerPeerId);
			event.Message = message;
			m_LocalEvents.push_back(std::move(event));
		}
		return {};
	}

	Result<void> NetworkSession::Kick(NetworkPeerId peer, NetworkDisconnectReason reason)
	{
		if (!IsServer())
			return Error("only a server kicks peers");
		if (peer == ServerPeerId)
			return Error("peer 0 is this server's own client: stop the network instead");
		RemotePeer* remote = FindPeer(peer);
		if (!remote || remote->State == PeerState::Disconnecting)
			return Error("there is no connected peer {}", peer);
		MP_CORE_INFO("Network: disconnecting client {} ({})", peer, NetworkDisconnectReasonName(reason));
		DropPeer(*remote, reason, m_LocalEvents);
		return {};
	}

	void NetworkSession::SendSpawn(NetworkPeerId peer, const SpawnMessage& message)
	{
		RemotePeer* remote = FindPeer(peer);
		if (!remote || remote->State == PeerState::Disconnecting || remote->State == PeerState::Pending)
			return;
		NetworkWriter writer;
		EncodeSpawn(writer, message);
		SendPacket(*remote, NetworkChannel::Reliable, writer.GetData(), true);
	}

	void NetworkSession::SendBind(NetworkPeerId peer, const BindMessage& message)
	{
		RemotePeer* remote = FindPeer(peer);
		if (!remote || remote->State == PeerState::Disconnecting || remote->State == PeerState::Pending)
			return;
		NetworkWriter writer;
		EncodeBind(writer, message);
		SendPacket(*remote, NetworkChannel::Reliable, writer.GetData(), true);
	}

	void NetworkSession::CompleteJoin(NetworkPeerId peer)
	{
		RemotePeer* remote = FindPeer(peer);
		if (!remote || remote->State != PeerState::Joining)
			return;
		NetworkWriter writer;
		EncodeReady(writer);
		SendPacket(*remote, NetworkChannel::Reliable, writer.GetData(), true);
		remote->State = PeerState::Connected;
	}

	void NetworkSession::BroadcastSpawn(const SpawnMessage& message)
	{
		NetworkWriter writer;
		EncodeSpawn(writer, message);
		SendToConnected(NetworkChannel::Reliable, writer.GetData(), true);
	}

	void NetworkSession::BroadcastDespawn(uint32_t networkId)
	{
		NetworkWriter writer;
		EncodeDespawn(writer, networkId);
		SendToConnected(NetworkChannel::Reliable, writer.GetData(), true);
	}

	void NetworkSession::BroadcastOwner(const OwnerMessage& message)
	{
		NetworkWriter writer;
		EncodeOwner(writer, message);
		SendToConnected(NetworkChannel::Reliable, writer.GetData(), true);
	}

	void NetworkSession::BroadcastSnapshot(const std::vector<std::vector<uint8_t>>& packets)
	{
		for (const std::vector<uint8_t>& packet : packets)
			SendToConnected(NetworkChannel::Snapshots, packet, false);
	}

	void NetworkSession::Flush()
	{
		if (!IsOffline())
			m_Transport->Flush();
	}

	void NetworkSession::KeepAlive()
	{
		if (!IsOffline())
			m_Transport->KeepAlive();
	}

	std::vector<NetworkSessionEvent> NetworkSession::Update(double now, uint32_t waitMilliseconds)
	{
		std::vector<NetworkSessionEvent> events = std::move(m_LocalEvents);
		m_LocalEvents.clear();
		// What arrived during a stall (a paused editor answering with KeepAlive, a slow frame) is handled now
		// in one go: a client sending steadily must not look like a flood, so the burst it may send covers
		// the whole time since the last update. Over any longer span the rate stays MaxMessagesPerSecond.
		m_BurstSeconds = m_LastUpdate ? std::max(1.0, now - *m_LastUpdate) : 1.0;
		m_LastUpdate = now;
		for (size_t handled = 0; handled < MaxEventsPerUpdate && !IsOffline(); handled++)
		{
			std::optional<TransportEvent> event = m_Transport->Poll(handled == 0 ? waitMilliseconds : 0);
			if (!event)
				break;
			if (m_Role == NetworkRole::Client)
				HandleClientEvent(*event, events);
			else
				HandleServerEvent(*event, now, events);
		}
		if (IsServer())
		{
			for (auto& [connection, peer] : m_Remote)
			{
				if (peer.State == PeerState::Pending && now > peer.HandshakeDeadline)
				{
					MP_CORE_WARN("Network: {} sent no valid Hello within {} s; disconnecting it", m_Transport->GetAddress(connection), m_Settings.HandshakeTimeout);
					DropPeer(peer, NetworkDisconnectReason::HandshakeTimeout, events);
				}
			}
		}
		return events;
	}

	void NetworkSession::DropPeer(RemotePeer& peer, NetworkDisconnectReason reason, std::vector<NetworkSessionEvent>& events)
	{
		if (peer.State == PeerState::Disconnecting)
			return;
		const bool known = peer.State == PeerState::Joining || peer.State == PeerState::Connected;
		m_Transport->Disconnect(peer.Connection, ToWire(reason), TransportDisconnect::Now);
		peer.State = PeerState::Disconnecting;
		if (known)
		{
			m_PeerConnections.erase(peer.Id);
			events.push_back(MakeDisconnected(peer.Id, reason));
		}
	}

	void NetworkSession::ReportMalformed(RemotePeer& peer, std::string_view what, std::vector<NetworkSessionEvent>& events)
	{
		const std::string who = peer.Id != 0 ? fmt::format("client {} ({})", peer.Id, m_Transport->GetAddress(peer.Connection)) : m_Transport->GetAddress(peer.Connection);
		MP_CORE_WARN("Network: {} sent malformed data ({}); disconnecting it", who, what);
		DropPeer(peer, NetworkDisconnectReason::MalformedData, events);
	}

	void NetworkSession::HandleServerEvent(TransportEvent& event, double now, std::vector<NetworkSessionEvent>& events)
	{
		switch (event.Type)
		{
			case TransportEventType::Connected:
			{
				RemotePeer peer;
				peer.Connection = event.Connection;
				peer.HandshakeDeadline = now + m_Settings.HandshakeTimeout;
				peer.Tokens = static_cast<double>(m_Settings.MaxMessagesPerSecond);
				peer.LastRefill = now;
				RemotePeer& added = m_Remote[event.Connection] = peer;
				if (event.Data != NetworkProtocolVersion)
				{
					MP_CORE_WARN("Network: refused {}: protocol {} (this server speaks {})", m_Transport->GetAddress(event.Connection), event.Data, NetworkProtocolVersion);
					DropPeer(added, NetworkDisconnectReason::ProtocolMismatch, events);
				}
				return;
			}
			case TransportEventType::Disconnected:
			{
				const auto it = m_Remote.find(event.Connection);
				if (it == m_Remote.end())
					return;
				RemotePeer& peer = it->second;
				if (peer.State == PeerState::Joining || peer.State == PeerState::Connected)
				{
					const NetworkDisconnectReason reason = NetworkDisconnectReasonFromWire(event.Data, true);
					MP_CORE_INFO("Network: client {} disconnected ({})", peer.Id, NetworkDisconnectReasonName(reason));
					m_PeerConnections.erase(peer.Id);
					events.push_back(MakeDisconnected(peer.Id, reason));
				}
				m_Remote.erase(it);
				return;
			}
			case TransportEventType::Received:
			{
				const auto it = m_Remote.find(event.Connection);
				if (it == m_Remote.end() || it->second.State == PeerState::Disconnecting)
					return;
				it->second.Stats.MessagesReceived++;
				it->second.Stats.BytesReceived += event.Payload.size();
				HandleServerPacket(it->second, event, now, events);
				return;
			}
		}
	}

	void NetworkSession::HandleServerPacket(RemotePeer& peer, const TransportEvent& event, double now, std::vector<NetworkSessionEvent>& events)
	{
		NetworkReader reader(event.Payload);
		uint8_t type = 0;
		if (!reader.ReadU8(type))
			return ReportMalformed(peer, reader.GetError(), events);
		if (!IsExpectedChannel(static_cast<NetworkMessageType>(type), event.Channel))
			return ReportMalformed(peer, fmt::format("a {} message on channel {}", MessageTypeName(type), event.Channel), events);
		switch (static_cast<NetworkMessageType>(type))
		{
			case NetworkMessageType::Hello:
				if (peer.State != PeerState::Pending)
					return ReportMalformed(peer, "a second Hello", events);
				return HandleHello(peer, reader, events);
			case NetworkMessageType::Message:
			{
				if (peer.State != PeerState::Connected)
					return ReportMalformed(peer, "a message before its handshake completed", events);
				// A second of burst (or the stall just handled), refilled at MaxMessagesPerSecond.
				const double rate = static_cast<double>(m_Settings.MaxMessagesPerSecond);
				peer.Tokens = std::min(rate * m_BurstSeconds, peer.Tokens + std::max(0.0, now - peer.LastRefill) * rate);
				peer.LastRefill = now;
				if (peer.Tokens < 1.0)
				{
					MP_CORE_WARN("Network: client {} ({}) sent more than {} messages per second; disconnecting it", peer.Id, m_Transport->GetAddress(peer.Connection), m_Settings.MaxMessagesPerSecond);
					return DropPeer(peer, NetworkDisconnectReason::RateLimited, events);
				}
				peer.Tokens -= 1.0;
				NetworkSessionEvent message = MakeEvent(NetworkSessionEventType::Message, peer.Id);
				if (!DecodeUserMessage(reader, message.Message, m_Entities, GetValueLimits()))
					return ReportMalformed(peer, reader.GetError(), events);
				events.push_back(std::move(message));
				return;
			}
			default:
				return ReportMalformed(peer, fmt::format("a {} message (type {}), which clients do not send", MessageTypeName(type), type), events);
		}
	}

	void NetworkSession::HandleHello(RemotePeer& peer, NetworkReader& reader, std::vector<NetworkSessionEvent>& events)
	{
		HelloMessage hello;
		if (!DecodeHello(reader, hello))
			return ReportMalformed(peer, reader.GetError(), events);
		const std::string address = m_Transport->GetAddress(peer.Connection);
		if (hello.Protocol != NetworkProtocolVersion)
		{
			MP_CORE_WARN("Network: refused {}: protocol {} (this server speaks {})", address, hello.Protocol, NetworkProtocolVersion);
			return DropPeer(peer, NetworkDisconnectReason::ProtocolMismatch, events);
		}
		if (hello.GameName != m_Settings.GameName || hello.GameVersion != m_Settings.GameVersion)
		{
			MP_CORE_WARN("Network: refused {}: it runs '{}' {} (this server runs '{}' {})", address, hello.GameName, hello.GameVersion, m_Settings.GameName, m_Settings.GameVersion);
			return DropPeer(peer, NetworkDisconnectReason::GameMismatch, events);
		}
		if (m_PeerConnections.size() >= m_Settings.MaxClients)
		{
			MP_CORE_WARN("Network: refused {}: the server is full ({} clients)", address, m_Settings.MaxClients);
			return DropPeer(peer, NetworkDisconnectReason::ServerFull, events);
		}
		// Never 0 (the server: a client with that ID would pass for it) nor a peer that is still here, even
		// after billions of handshakes wrapped the counter around.
		const std::optional<NetworkPeerId> id = AllocateNetworkId(m_NextPeerId, m_PeerConnections.size(), [this](NetworkPeerId candidate) { return m_PeerConnections.contains(candidate); });
		if (!id)
		{
			MP_CORE_WARN("Network: refused {}: no peer ID is free", address);
			return DropPeer(peer, NetworkDisconnectReason::ServerFull, events);
		}
		peer.Id = *id;
		peer.State = PeerState::Joining;
		m_PeerConnections[peer.Id] = peer.Connection;
		WelcomeMessage welcome;
		welcome.Peer = peer.Id;
		welcome.TickRate = m_TickRate;
		welcome.SendRate = m_SendRate;
		welcome.Tick = m_Tick;
		NetworkWriter writer;
		EncodeWelcome(writer, welcome);
		SendPacket(peer, NetworkChannel::Reliable, writer.GetData(), true);
		MP_CORE_INFO("Network: client {} joined from {}", peer.Id, address);
		events.push_back(MakeEvent(NetworkSessionEventType::PeerConnected, peer.Id));
	}

	void NetworkSession::HandleClientEvent(TransportEvent& event, std::vector<NetworkSessionEvent>& events)
	{
		if (event.Connection != m_Server.Connection)
			return;
		switch (event.Type)
		{
			case TransportEventType::Connected:
			{
				m_Server.State = PeerState::Joining;
				HelloMessage hello;
				hello.GameName = m_Settings.GameName;
				hello.GameVersion = m_Settings.GameVersion;
				NetworkWriter writer;
				EncodeHello(writer, hello);
				SendPacket(m_Server, NetworkChannel::Reliable, writer.GetData(), true);
				return;
			}
			case TransportEventType::Disconnected:
				return EndClientSession(NetworkDisconnectReasonFromWire(event.Data, m_Server.State != PeerState::Pending), events);
			case TransportEventType::Received:
				m_Server.Stats.MessagesReceived++;
				m_Server.Stats.BytesReceived += event.Payload.size();
				return HandleClientPacket(event, events);
		}
	}

	void NetworkSession::HandleClientPacket(const TransportEvent& event, std::vector<NetworkSessionEvent>& events)
	{
		NetworkReader reader(event.Payload);
		uint8_t type = 0;
		const auto malformed = [&](std::string_view what) {
			MP_CORE_WARN("Network: the server sent malformed data ({}); disconnecting", what);
			m_Transport->Disconnect(m_Server.Connection, ToWire(NetworkDisconnectReason::MalformedData), TransportDisconnect::Now);
			EndClientSession(NetworkDisconnectReason::MalformedData, events);
		};
		if (!reader.ReadU8(type))
			return malformed(reader.GetError());
		const auto messageType = static_cast<NetworkMessageType>(type);
		if (!IsExpectedChannel(messageType, event.Channel))
			return malformed(fmt::format("a {} message on channel {}", MessageTypeName(type), event.Channel));
		if (messageType != NetworkMessageType::Welcome && !m_Welcomed)
			return malformed(fmt::format("a {} message before Welcome", MessageTypeName(type)));
		NetworkSessionEvent result = MakeEvent(NetworkSessionEventType::Message, ServerPeerId);
		bool decoded = false;
		switch (messageType)
		{
			case NetworkMessageType::Welcome:
				if (m_Welcomed)
					return malformed("a second Welcome");
				result.Type = NetworkSessionEventType::Welcome;
				decoded = DecodeWelcome(reader, result.Welcome);
				if (decoded)
				{
					m_Welcomed = true;
					m_LocalPeer = result.Welcome.Peer;
					m_TickRate = result.Welcome.TickRate;
					m_SendRate = result.Welcome.SendRate;
				}
				break;
			case NetworkMessageType::Spawn:
				result.Type = NetworkSessionEventType::Spawn;
				decoded = DecodeSpawn(reader, result.Spawn);
				break;
			case NetworkMessageType::Bind:
				result.Type = NetworkSessionEventType::Bind;
				decoded = DecodeBind(reader, result.Bind);
				break;
			case NetworkMessageType::Despawn:
				result.Type = NetworkSessionEventType::Despawn;
				decoded = DecodeDespawn(reader, result.Owner.NetworkId);
				break;
			case NetworkMessageType::Owner:
				result.Type = NetworkSessionEventType::Owner;
				decoded = DecodeOwner(reader, result.Owner);
				break;
			case NetworkMessageType::Snapshot:
				result.Type = NetworkSessionEventType::Snapshot;
				decoded = DecodeSnapshot(reader, result.Snapshot);
				break;
			case NetworkMessageType::Message:
				decoded = DecodeUserMessage(reader, result.Message, m_Entities, GetValueLimits());
				break;
			case NetworkMessageType::Ready:
				if (m_Ready)
					return malformed("a second Ready");
				result.Type = NetworkSessionEventType::PeerConnected;
				decoded = DecodeReady(reader);
				if (decoded)
				{
					m_Ready = true;
					MP_CORE_INFO("Network: connected as client {}", m_LocalPeer.value_or(0));
				}
				break;
			default:
				return malformed(fmt::format("a {} message (type {}), which servers do not send", MessageTypeName(type), type));
		}
		if (!decoded)
			return malformed(reader.GetError());
		events.push_back(std::move(result));
	}

	void NetworkSession::EndClientSession(NetworkDisconnectReason reason, std::vector<NetworkSessionEvent>& events)
	{
		MP_CORE_INFO("Network: the connection to the server ended ({})", NetworkDisconnectReasonName(reason));
		events.push_back(MakeDisconnected(ServerPeerId, reason));
		// The goodbye (if any) leaves before the socket closes.
		m_Transport->Flush();
		m_Transport->Close();
		Reset();
	}

}
