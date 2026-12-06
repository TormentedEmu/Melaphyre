#include "Networking/NetworkTestUtils.h"

#include <doctest/doctest.h>

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::Tests {

	Scope<MemoryTransport> MemoryNetwork::CreateTransport()
	{
		return CreateScope<MemoryTransport>(*this);
	}

	MemoryTransport::MemoryTransport(MemoryNetwork& network)
		: m_Network(network)
	{
	}

	MemoryTransport::~MemoryTransport()
	{
		Close();
	}

	Result<void> MemoryTransport::Listen(const std::string& address, uint16_t port, uint32_t maxConnections, const TransportLimits& limits)
	{
		if (m_Open)
			return Error("the transport is already open");
		(void)address;
		if (port == 0)
			port = m_Network.m_NextPort++;
		if (m_Network.m_Listeners.contains(port))
			return Error("port {} is in use", port);
		m_Network.m_Listeners[port] = this;
		m_Port = port;
		m_MaxConnections = maxConnections;
		m_MaxPacketSize = limits.MaxPacketSize;
		m_Open = true;
		m_Listening = true;
		return {};
	}

	Result<TransportConnection> MemoryTransport::Connect(const std::string& host, uint16_t port, uint32_t connectData, const TransportLimits& limits)
	{
		if (m_Open)
			return Error("the transport is already open");
		(void)host;
		m_Open = true;
		m_Port = port;
		m_MaxPacketSize = limits.MaxPacketSize;
		const TransportConnection mine = m_Network.m_NextConnection++;
		const auto listener = m_Network.m_Listeners.find(port);
		if (listener == m_Network.m_Listeners.end() || listener->second->m_Links.size() >= listener->second->m_MaxConnections)
		{
			// Nobody answers: the attempt fails at the next poll, like a timed-out connection.
			TransportEvent failed;
			failed.Type = TransportEventType::Disconnected;
			failed.Connection = mine;
			Push(std::move(failed));
			return mine;
		}
		MemoryTransport* server = listener->second;
		const TransportConnection theirs = m_Network.m_NextConnection++;
		m_Links[mine] = Peer{ server, theirs };
		server->m_Links[theirs] = Peer{ this, mine };
		TransportEvent accepted;
		accepted.Type = TransportEventType::Connected;
		accepted.Connection = theirs;
		accepted.Data = connectData;
		server->Push(std::move(accepted));
		TransportEvent connected;
		connected.Type = TransportEventType::Connected;
		connected.Connection = mine;
		Push(std::move(connected));
		return mine;
	}

	void MemoryTransport::Close()
	{
		if (!m_Open)
			return;
		// The other sides never hear a goodbye: they see a timeout.
		for (const auto& [connection, peer] : m_Links)
		{
			TransportEvent lost;
			lost.Type = TransportEventType::Disconnected;
			lost.Connection = peer.OtherConnection;
			peer.Other->Push(std::move(lost));
			peer.Other->m_Links.erase(peer.OtherConnection);
		}
		m_Links.clear();
		m_Queue.clear();
		if (m_Listening)
			m_Network.m_Listeners.erase(m_Port);
		m_Listening = false;
		m_Open = false;
		m_Port = 0;
	}

	bool MemoryTransport::Send(TransportConnection connection, uint8_t channel, std::span<const uint8_t> data, bool reliable)
	{
		(void)reliable;
		const auto it = m_Links.find(connection);
		if (it == m_Links.end() || data.size() > m_MaxPacketSize)
			return false;
		m_Sent.push_back(SentPacket{ channel, std::vector<uint8_t>(data.begin(), data.end()) });
		TransportEvent received;
		received.Type = TransportEventType::Received;
		received.Connection = it->second.OtherConnection;
		received.Channel = channel;
		received.Payload.assign(data.begin(), data.end());
		it->second.Other->Push(std::move(received));
		return true;
	}

	void MemoryTransport::Disconnect(TransportConnection connection, uint32_t reason, TransportDisconnect mode)
	{
		(void)mode;
		const auto it = m_Links.find(connection);
		if (it == m_Links.end())
			return;
		TransportEvent theirs;
		theirs.Type = TransportEventType::Disconnected;
		theirs.Connection = it->second.OtherConnection;
		theirs.Data = reason;
		it->second.Other->Push(std::move(theirs));
		it->second.Other->m_Links.erase(it->second.OtherConnection);
		TransportEvent mine;
		mine.Type = TransportEventType::Disconnected;
		mine.Connection = connection;
		mine.Data = reason;
		Push(std::move(mine));
		m_Links.erase(it);
	}

	std::optional<TransportEvent> MemoryTransport::Poll(uint32_t waitMilliseconds)
	{
		(void)waitMilliseconds;
		if (m_Queue.empty())
			return std::nullopt;
		TransportEvent event = std::move(m_Queue.front());
		m_Queue.pop_front();
		return event;
	}

	std::optional<TransportStatistics> MemoryTransport::GetStatistics(TransportConnection connection) const
	{
		if (!m_Links.contains(connection))
			return std::nullopt;
		return TransportStatistics();
	}

	std::string MemoryTransport::GetAddress(TransportConnection connection) const
	{
		if (!m_Links.contains(connection))
			return {};
		return fmt::format("memory:{}", connection);
	}

	uint16_t ReserveLoopbackPort()
	{
		Scope<NetworkTransport> probe = CreateUdpTransport();
		REQUIRE(probe->Listen("127.0.0.1", 0, 1, TransportLimits()).IsOk());
		const uint16_t port = probe->GetPort();
		probe->Close();
		REQUIRE(port != 0);
		return port;
	}

	bool RunUntil(const std::function<bool()>& done, const std::function<void()>& step, int maxSteps)
	{
		for (int i = 0; i < maxSteps; i++)
		{
			if (done())
				return true;
			step();
		}
		return done();
	}

}
