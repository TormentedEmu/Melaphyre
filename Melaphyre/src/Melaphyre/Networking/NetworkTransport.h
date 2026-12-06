#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Melaphyre {

	// A connection of a NetworkTransport: an opaque handle that is never reused while the transport is
	// open. 0 is no connection.
	using TransportConnection = uint32_t;
	inline constexpr TransportConnection NoTransportConnection = 0;

	enum class TransportEventType : uint8_t
	{
		Connected = 0, // a connection completed (servers: a new client; clients: the server answered)
		Disconnected,  // a connection ended; Data is the reason the other side sent (0: none, a timeout)
		Received       // a packet arrived on Channel
	};

	struct TransportEvent
	{
		TransportEventType Type = TransportEventType::Received;
		TransportConnection Connection = NoTransportConnection;
		uint32_t Data = 0;   // Connected: the client's connect data (servers); Disconnected: the reason data
		uint8_t Channel = 0; // Received
		std::vector<uint8_t> Payload;
	};

	enum class TransportDisconnect : uint8_t
	{
		Now = 0,    // drop queued packets; the other side learns the reason if the notice arrives
		AfterQueued // send what is queued first (graceful)
	};

	// Bounds on what a remote side can make the transport hold: a packet larger than MaxPacketSize is
	// refused (sent or received), and a connection's received-but-undelivered data beyond MaxWaitingData
	// is dropped. Timeout: a connection that stops answering for this long is disconnected.
	struct TransportLimits
	{
		size_t MaxPacketSize = 32 * 1024;
		size_t MaxWaitingData = 256 * 1024;
		uint32_t TimeoutMilliseconds = 10'000;
		uint8_t ChannelCount = 3;
	};

	struct TransportStatistics
	{
		uint32_t RoundTripTime = 0;         // milliseconds, smoothed
		uint32_t RoundTripTimeVariance = 0; // milliseconds
		float PacketLoss = 0.0f;            // 0 to 1, reliable packets
		uint32_t ReliableBytesInFlight = 0; // sent reliably, not yet acknowledged by the other side
	};

	// A message-oriented, connection-based transport (Docs/Design/Networking.md §3.1): packets are
	// delivered whole, reliable ones in order per channel, unreliable ones sequenced per channel (late ones
	// are dropped). The transport never interprets payloads. One role per transport: Listen (a server) or
	// Connect (a client). Main thread only.
	class NetworkTransport
	{
	public:
		virtual ~NetworkTransport() = default;

		// Listens on address:port (an IPv4 address; port 0 picks an ephemeral port, see GetPort()) for up to
		// maxConnections connections.
		virtual Result<void> Listen(const std::string& address, uint16_t port, uint32_t maxConnections, const TransportLimits& limits) = 0;
		// Starts connecting to host:port (an IPv4 address or a host name, resolved before this returns);
		// `connectData` reaches the server's Connected event.
		virtual Result<TransportConnection> Connect(const std::string& host, uint16_t port, uint32_t connectData, const TransportLimits& limits) = 0;
		// Closes the socket and forgets every connection at once, without notifying anyone.
		virtual void Close() = 0;
		virtual bool IsOpen() const = 0;
		// The bound port (servers) or the remote port (clients); 0 when closed.
		virtual uint16_t GetPort() const = 0;

		// Queues a packet; false (nothing queued) for an unknown connection, a channel out of range or a packet
		// larger than the limit.
		virtual bool Send(TransportConnection connection, uint8_t channel, std::span<const uint8_t> data, bool reliable) = 0;
		// Ends a connection: a Disconnected event follows (also for Now, once the transport noticed).
		virtual void Disconnect(TransportConnection connection, uint32_t reason, TransportDisconnect mode) = 0;
		// The next event, waiting up to `waitMilliseconds` for one when none is ready (0: never waits).
		virtual std::optional<TransportEvent> Poll(uint32_t waitMilliseconds) = 0;
		// Sends the queued packets now.
		virtual void Flush() = 0;
		// Answers the other side (acknowledgements, pings) without delivering events, which wait for the
		// next Poll: connections survive while the game runs no frames (a paused editor). A connection that
		// arrives meanwhile completes at the next Poll (ENet takes data only from delivered connections).
		virtual void KeepAlive() = 0;
		virtual std::optional<TransportStatistics> GetStatistics(TransportConnection connection) const = 0;
		// "address:port" of the other side, for log messages; empty for an unknown connection.
		virtual std::string GetAddress(TransportConnection connection) const = 0;
		// "address:port" the socket is bound to; empty when closed. A client of a server on this machine
		// binds 127.0.0.1 only, so it never listens on every network (firewall prompts).
		virtual std::string GetLocalAddress() const = 0;
	};

	// The UDP transport (ENet, Platform/ENet/ENetTransport.cpp).
	Scope<NetworkTransport> CreateUdpTransport();

}
