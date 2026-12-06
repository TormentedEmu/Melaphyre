#include "mppch.h"
#include "Melaphyre/Networking/NetworkTransport.h"

#include "Melaphyre/Networking/NetworkIds.h"

#include <enet/enet.h>

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

// The UDP transport of the networking module on ENet 1.3 (Docs/Design/Networking.md §2, §3.1). This is
// the only file that includes ENet: its headers bring the system's socket headers.

namespace Melaphyre {

	namespace {

		// enet_initialize (WSAStartup and a 1 ms timer period on Windows) while at least one transport is
		// open, so processes that never use the network never pay for it.
		std::mutex s_LibraryMutex;
		uint32_t s_LibraryUsers = 0;

		bool AcquireLibrary()
		{
			std::scoped_lock lock(s_LibraryMutex);
			if (s_LibraryUsers == 0 && enet_initialize() != 0)
				return false;
			s_LibraryUsers++;
			return true;
		}

		void ReleaseLibrary()
		{
			std::scoped_lock lock(s_LibraryMutex);
			if (s_LibraryUsers == 0)
				return;
			if (--s_LibraryUsers == 0)
				enet_deinitialize();
		}

		void* ToPeerData(TransportConnection connection)
		{
			return reinterpret_cast<void*>(static_cast<uintptr_t>(connection));
		}

		TransportConnection FromPeerData(const ENetPeer* peer)
		{
			return static_cast<TransportConnection>(reinterpret_cast<uintptr_t>(peer->data));
		}

		std::string FormatAddress(const ENetAddress& address)
		{
			char host[64] = {};
			if (enet_address_get_host_ip(&address, host, sizeof(host)) != 0)
				return fmt::format("?:{}", address.port);
			return fmt::format("{}:{}", host, address.port);
		}

		void ApplyTimeout(ENetPeer* peer, uint32_t timeoutMilliseconds)
		{
			// 0 keeps ENet's retransmission limit; the minimum may not exceed the maximum.
			enet_peer_timeout(peer, 0, std::min<uint32_t>(timeoutMilliseconds, ENET_PEER_TIMEOUT_MINIMUM), timeoutMilliseconds);
		}

		class ENetTransport final : public NetworkTransport
		{
		public:
			~ENetTransport() override
			{
				Close();
			}

			Result<void> Listen(const std::string& address, uint16_t port, uint32_t maxConnections, const TransportLimits& limits) override
			{
				if (m_Host)
					return Error("the transport is already open");
				if (maxConnections == 0 || maxConnections >= ENET_PROTOCOL_MAXIMUM_PEER_ID)
					return Error("cannot accept {} connections (1 to {})", maxConnections, ENET_PROTOCOL_MAXIMUM_PEER_ID - 1);
				ENetAddress bind = {};
				if (enet_address_set_host_ip(&bind, address.c_str()) != 0)
					return Error("'{}' is not an IPv4 address", address);
				bind.port = port;
				if (!AcquireLibrary())
					return Error("the network library could not be initialized");
				m_Host = enet_host_create(&bind, maxConnections, limits.ChannelCount, 0, 0);
				if (!m_Host)
				{
					ReleaseLibrary();
					return Error("cannot listen on {}:{} (is another program using the port?)", address, port);
				}
				Configure(limits);
				m_Server = true;
				return {};
			}

			Result<TransportConnection> Connect(const std::string& host, uint16_t port, uint32_t connectData, const TransportLimits& limits) override
			{
				if (m_Host)
					return Error("the transport is already open");
				if (port == 0)
					return Error("cannot connect to port 0");
				if (!AcquireLibrary())
					return Error("the network library could not be initialized");
				ENetAddress remote = {};
				// An address needs no lookup; a host name is resolved now (it may take a while).
				if (enet_address_set_host_ip(&remote, host.c_str()) != 0 && enet_address_set_host(&remote, host.c_str()) != 0)
				{
					ReleaseLibrary();
					return Error("cannot resolve the host '{}'", host);
				}
				remote.port = port;
				// A server on this machine is reached from 127.0.0.1: the client socket never listens on every
				// network (which would raise firewall prompts in tests and local sessions).
				ENetAddress loopback = {};
				loopback.host = ENET_HOST_TO_NET_32(0x7F000001u);
				const bool local = (ENET_NET_TO_HOST_32(remote.host) >> 24) == 127;
				m_Host = enet_host_create(local ? &loopback : nullptr, 1, limits.ChannelCount, 0, 0);
				if (!m_Host)
				{
					ReleaseLibrary();
					return Error("cannot open a UDP socket");
				}
				Configure(limits);
				ENetPeer* peer = enet_host_connect(m_Host, &remote, limits.ChannelCount, connectData);
				if (!peer)
				{
					Close();
					return Error("cannot start a connection to {}:{}", host, port);
				}
				ApplyTimeout(peer, m_TimeoutMilliseconds);
				m_RemotePort = port;
				const TransportConnection connection = Register(peer);
				if (connection == NoTransportConnection)
				{
					Close();
					return Error("cannot start a connection to {}:{}", host, port);
				}
				return connection;
			}

			void Close() override
			{
				if (!m_Host)
					return;
				enet_host_destroy(m_Host);
				m_Host = nullptr;
				m_Peers.clear();
				m_Server = false;
				m_RemotePort = 0;
				ReleaseLibrary();
			}

			bool IsOpen() const override { return m_Host != nullptr; }

			uint16_t GetPort() const override
			{
				if (!m_Host)
					return 0;
				return m_Server ? m_Host->address.port : m_RemotePort;
			}

			bool Send(TransportConnection connection, uint8_t channel, std::span<const uint8_t> data, bool reliable) override
			{
				ENetPeer* peer = FindPeer(connection);
				if (!peer || channel >= peer->channelCount || data.size() > m_Host->maximumPacketSize)
					return false;
				// Unreliable packets larger than a datagram travel as unreliable fragments (all or nothing):
				// without the flag ENet 1.3 sends them as reliable fragments, retransmitted and holding up the
				// channel.
				ENetPacket* packet = enet_packet_create(data.data(), data.size(), reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT);
				if (!packet)
					return false;
				if (enet_peer_send(peer, channel, packet) != 0)
				{
					enet_packet_destroy(packet);
					return false;
				}
				return true;
			}

			void Disconnect(TransportConnection connection, uint32_t reason, TransportDisconnect mode) override
			{
				ENetPeer* peer = FindPeer(connection);
				if (!peer)
					return;
				if (mode == TransportDisconnect::AfterQueued)
					enet_peer_disconnect_later(peer, reason);
				else
					enet_peer_disconnect(peer, reason);
			}

			std::optional<TransportEvent> Poll(uint32_t waitMilliseconds) override
			{
				if (!m_Host)
					return std::nullopt;
				ENetEvent event = {};
				const int serviced = enet_host_service(m_Host, &event, waitMilliseconds);
				if (serviced < 0)
				{
					if (!m_WarnedSocketError)
						MP_CORE_WARN("Network: the UDP socket reported an error; datagrams may have been lost");
					m_WarnedSocketError = true;
					return std::nullopt;
				}
				if (serviced == 0)
					return std::nullopt;

				TransportEvent result;
				switch (event.type)
				{
					case ENET_EVENT_TYPE_CONNECT:
						result.Type = TransportEventType::Connected;
						// A client's peer was registered by Connect(); a server learns of its peers here.
						if (!event.peer->data)
						{
							if (Register(event.peer) == NoTransportConnection)
							{
								enet_peer_disconnect_now(event.peer, 0);
								return std::nullopt;
							}
							ApplyTimeout(event.peer, m_TimeoutMilliseconds);
						}
						result.Connection = FromPeerData(event.peer);
						result.Data = event.data;
						return result;
					case ENET_EVENT_TYPE_DISCONNECT:
						result.Type = TransportEventType::Disconnected;
						result.Connection = FromPeerData(event.peer);
						result.Data = event.data;
						m_Peers.erase(result.Connection);
						event.peer->data = nullptr;
						// A server never learned of a peer that failed before connecting: nothing to report.
						if (result.Connection == NoTransportConnection)
							return std::nullopt;
						return result;
					case ENET_EVENT_TYPE_RECEIVE:
						result.Type = TransportEventType::Received;
						result.Connection = FromPeerData(event.peer);
						result.Channel = event.channelID;
						result.Payload.assign(event.packet->data, event.packet->data + event.packet->dataLength);
						enet_packet_destroy(event.packet);
						if (result.Connection == NoTransportConnection)
							return std::nullopt;
						return result;
					case ENET_EVENT_TYPE_NONE: break;
				}
				return std::nullopt;
			}

			void Flush() override
			{
				if (m_Host)
					enet_host_flush(m_Host);
			}

			std::optional<TransportStatistics> GetStatistics(TransportConnection connection) const override
			{
				const auto it = m_Peers.find(connection);
				if (it == m_Peers.end())
					return std::nullopt;
				const ENetPeer* peer = it->second;
				TransportStatistics statistics;
				statistics.RoundTripTime = peer->roundTripTime;
				statistics.RoundTripTimeVariance = peer->roundTripTimeVariance;
				statistics.PacketLoss = std::clamp(static_cast<float>(peer->packetLoss) / static_cast<float>(ENET_PEER_PACKET_LOSS_SCALE), 0.0f, 1.0f);
				statistics.ReliableBytesInFlight = peer->reliableDataInTransit;
				return statistics;
			}

			std::string GetAddress(TransportConnection connection) const override
			{
				const ENetPeer* peer = FindPeer(connection);
				return peer ? FormatAddress(peer->address) : std::string();
			}

			void KeepAlive() override
			{
				// Without an event ENet receives, acknowledges and checks timeouts, and keeps what arrived
				// (connections, packets, disconnections) for the next Poll.
				if (m_Host)
					enet_host_service(m_Host, nullptr, 0);
			}

			std::string GetLocalAddress() const override
			{
				ENetAddress address = {};
				if (!m_Host || enet_socket_get_address(m_Host->socket, &address) != 0)
					return {};
				return FormatAddress(address);
			}
		private:
			void Configure(const TransportLimits& limits)
			{
				m_Host->maximumPacketSize = limits.MaxPacketSize;
				m_Host->maximumWaitingData = limits.MaxWaitingData;
				m_TimeoutMilliseconds = std::max<uint32_t>(limits.TimeoutMilliseconds, 1);
			}

			TransportConnection Register(ENetPeer* peer)
			{
				// Never 0 (NoTransportConnection) nor a live handle, also once the counter wrapped around.
				const std::optional<TransportConnection> connection = AllocateNetworkId(m_NextConnection, m_Peers.size(), [this](TransportConnection candidate) { return m_Peers.contains(candidate); });
				if (!connection)
					return NoTransportConnection;
				peer->data = ToPeerData(*connection);
				m_Peers[*connection] = peer;
				return *connection;
			}

			ENetPeer* FindPeer(TransportConnection connection) const
			{
				const auto it = m_Peers.find(connection);
				return it == m_Peers.end() ? nullptr : it->second;
			}
		private:
			ENetHost* m_Host = nullptr;
			std::unordered_map<TransportConnection, ENetPeer*> m_Peers;
			TransportConnection m_NextConnection = 1;
			uint32_t m_TimeoutMilliseconds = 10'000;
			uint16_t m_RemotePort = 0;
			bool m_Server = false;
			bool m_WarnedSocketError = false;
		};

	}

	Scope<NetworkTransport> CreateUdpTransport()
	{
		return CreateScope<ENetTransport>();
	}

}
