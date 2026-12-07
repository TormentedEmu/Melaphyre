#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Networking/NetworkTransport.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Melaphyre::Tests {

	class MemoryTransport;

	// A deterministic network inside one process for NetworkTransport users (Docs/Design/Networking.md §9):
	// a packet sent is in the other side's queue at once, in order, never lost. Connections to a port nobody
	// listens on fail at the client's next Poll(). Must outlive its transports.
	class MemoryNetwork
	{
	public:
		MemoryNetwork() = default;
		MemoryNetwork(const MemoryNetwork&) = delete;
		MemoryNetwork& operator=(const MemoryNetwork&) = delete;

		Scope<MemoryTransport> CreateTransport();
	private:
		friend class MemoryTransport;

		std::map<uint16_t, MemoryTransport*> m_Listeners;
		uint16_t m_NextPort = 40000;
		TransportConnection m_NextConnection = 1;
	};

	class MemoryTransport final : public NetworkTransport
	{
	public:
		explicit MemoryTransport(MemoryNetwork& network);
		~MemoryTransport() override;

		Result<void> Listen(const std::string& address, uint16_t port, uint32_t maxConnections, const TransportLimits& limits) override;
		Result<TransportConnection> Connect(const std::string& host, uint16_t port, uint32_t connectData, const TransportLimits& limits) override;
		void Close() override;
		bool IsOpen() const override { return m_Open; }
		uint16_t GetPort() const override { return m_Port; }
		bool Send(TransportConnection connection, uint8_t channel, std::span<const uint8_t> data, bool reliable) override;
		void Disconnect(TransportConnection connection, uint32_t reason, TransportDisconnect mode) override;
		std::optional<TransportEvent> Poll(uint32_t waitMilliseconds) override;
		void Flush() override {}
		void KeepAlive() override { m_KeepAlives++; }
		std::optional<TransportStatistics> GetStatistics(TransportConnection connection) const override;
		std::string GetAddress(TransportConnection connection) const override;
		std::string GetLocalAddress() const override { return m_Open ? "memory:" + std::to_string(m_Port) : std::string(); }

		// Packets this side sent, in order (channel and bytes), for checks of what went out.
		struct SentPacket
		{
			uint8_t Channel = 0;
			std::vector<uint8_t> Data;
		};
		const std::vector<SentPacket>& GetSent() const { return m_Sent; }
		size_t GetConnectionCount() const { return m_Links.size(); }
		// How often KeepAlive was called (the editor answers peers while Play mode is paused).
		size_t GetKeepAliveCount() const { return m_KeepAlives; }
	private:
		struct Peer
		{
			MemoryTransport* Other = nullptr;
			TransportConnection OtherConnection = NoTransportConnection;
		};

		void Push(TransportEvent event) { m_Queue.push_back(std::move(event)); }
	private:
		MemoryNetwork& m_Network;
		std::map<TransportConnection, Peer> m_Links;
		std::deque<TransportEvent> m_Queue;
		std::vector<SentPacket> m_Sent;
		size_t m_KeepAlives = 0;
		uint32_t m_MaxConnections = 0;
		size_t m_MaxPacketSize = 0;
		uint16_t m_Port = 0;
		bool m_Open = false;
		bool m_Listening = false;
	};

	// A free UDP port on 127.0.0.1 at the time of the call, for tests that start processes which must agree
	// on a port (a server bound to port 0 cannot tell another process which port it got). Another program
	// could take the port before it is used; nothing else on a test machine binds ports at random. UDP only:
	// never hand it to a TCP listener (a UDP-free port may be in a TCP range Windows excludes); TCP servers
	// in tests listen on port 0 and report the port they got (the game player's attach line, session files).
	uint16_t ReserveLoopbackPort();

	// Steps `step` up to `maxSteps` times until `done` returns true; returns whether it did.
	bool RunUntil(const std::function<bool()>& done, const std::function<void()>& step, int maxSteps);

}
