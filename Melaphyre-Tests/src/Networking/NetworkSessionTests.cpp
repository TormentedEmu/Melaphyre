#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Networking/NetworkTestUtils.h"

#include "Melaphyre/Networking/NetworkCodec.h"
#include "Melaphyre/Networking/NetworkProtocol.h"
#include "Melaphyre/Networking/NetworkSession.h"
#include "Melaphyre/Networking/NetworkTransport.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The session layer (Docs/Design/Networking.md §3.2, §4, §7) over the in-memory transport, where every
// packet arrives at once and in order, so each exchange is a fixed number of updates; and once over real
// UDP on 127.0.0.1.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	NetworkSessionSettings TestSettings()
	{
		NetworkSessionSettings settings;
		settings.GameName = "Session Test";
		settings.GameVersion = "1.0";
		settings.MaxClients = 4;
		settings.MaxMessagesPerSecond = 100;
		return settings;
	}

	// The events of one update, and helpers to find them.
	struct Events
	{
		std::vector<NetworkSessionEvent> List;

		size_t Count(NetworkSessionEventType type) const
		{
			return static_cast<size_t>(std::count_if(List.begin(), List.end(), [type](const NetworkSessionEvent& event) { return event.Type == type; }));
		}

		const NetworkSessionEvent* Find(NetworkSessionEventType type) const
		{
			for (const NetworkSessionEvent& event : List)
			{
				if (event.Type == type)
					return &event;
			}
			return nullptr;
		}
	};

	Events Pump(NetworkSession& session, double now = 0.0)
	{
		return Events{ session.Update(now) };
	}

	UserMessage MakeMessage(std::string name, Value data = Value())
	{
		UserMessage message;
		message.Name = std::move(name);
		message.Data = std::move(data);
		return message;
	}

	// A server and a client that completed the handshake (the client is peer 1).
	struct ConnectedPair
	{
		MemoryNetwork Network;
		NetworkSession Server;
		NetworkSession Client;
		uint16_t Port = 0;

		explicit ConnectedPair(const NetworkSessionSettings& settings = TestSettings())
			: Server(Network.CreateTransport()), Client(Network.CreateTransport())
		{
			Result<uint16_t> port = Server.StartServer("127.0.0.1", 0, settings, false);
			REQUIRE(port.IsOk());
			Port = *port;
			REQUIRE(Client.Connect("127.0.0.1", Port, settings).IsOk());
			Pump(Client);                 // connected: Hello goes out
			Events joined = Pump(Server); // accepted: Welcome goes out
			REQUIRE(joined.Count(NetworkSessionEventType::PeerConnected) == 1);
			Server.CompleteJoin(joined.Find(NetworkSessionEventType::PeerConnected)->Peer);
			Events ready = Pump(Client); // Welcome, then Ready
			REQUIRE(ready.Count(NetworkSessionEventType::Welcome) == 1);
			REQUIRE(ready.Count(NetworkSessionEventType::PeerConnected) == 1);
		}
	};

}

TEST_SUITE("Networking")
{
	TEST_CASE("Network session: the handshake welcomes a client with its peer ID")
	{
		ConnectedPair pair;
		CHECK(pair.Server.GetRole() == NetworkRole::Server);
		CHECK(pair.Server.GetLocalPeer() == ServerPeerId);
		CHECK(pair.Server.GetPeers() == std::vector<NetworkPeerId>{ 1 });
		CHECK(pair.Client.GetRole() == NetworkRole::Client);
		CHECK(pair.Client.IsConnected());
		CHECK(pair.Client.GetLocalPeer() == 1u);
		CHECK(pair.Client.GetPeers() == std::vector<NetworkPeerId>{ 0 });
		CHECK(pair.Client.GetTickRate() == 60);
		CHECK(pair.Client.GetPort() == pair.Port);
		CHECK(pair.Server.IsPeerConnected(1));
		CHECK_FALSE(pair.Server.IsPeerConnected(2));

		// Peer IDs are never reused within a session.
		NetworkSession second(pair.Network.CreateTransport());
		REQUIRE(second.Connect("127.0.0.1", pair.Port, TestSettings()).IsOk());
		Pump(second);
		Events joined = Pump(pair.Server);
		REQUIRE(joined.Find(NetworkSessionEventType::PeerConnected));
		CHECK(joined.Find(NetworkSessionEventType::PeerConnected)->Peer == 2);
		second.Stop(NetworkDisconnectReason::Disconnected, 0);
		Events left = Pump(pair.Server);
		REQUIRE(left.Find(NetworkSessionEventType::PeerDisconnected));
		CHECK(left.Find(NetworkSessionEventType::PeerDisconnected)->Peer == 2);
		CHECK(left.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::Disconnected);
	}

	TEST_CASE("Network session: messages travel both ways, reliable or not, and statistics count them")
	{
		ConnectedPair pair;
		REQUIRE(pair.Client.Send(ServerPeerId, MakeMessage("Input", Value::Vec2(glm::vec2(1.0f, 0.0f))), false).IsOk());
		Events atServer = Pump(pair.Server);
		const NetworkSessionEvent* input = atServer.Find(NetworkSessionEventType::Message);
		REQUIRE(input);
		CHECK(input->Peer == 1);
		CHECK(input->Message.Name == "Input");
		CHECK(input->Message.Data == Value::Vec2(glm::vec2(1.0f, 0.0f)));

		REQUIRE(pair.Server.Send(1, MakeMessage("Score", Value::Int(5)), true).IsOk());
		REQUIRE(pair.Server.Broadcast(MakeMessage("Tick", Value::Map({ { "n", Value::Int(1) } })), true).IsOk());
		Events atClient = Pump(pair.Client);
		REQUIRE(atClient.Count(NetworkSessionEventType::Message) == 2);
		CHECK(atClient.List[0].Message.Name == "Score");
		CHECK(atClient.List[0].Peer == ServerPeerId);
		CHECK(atClient.List[1].Message.Data.Find("n")->GetInt() == 1);

		const std::optional<NetworkPeerStats> stats = pair.Server.GetStats(1);
		REQUIRE(stats);
		CHECK(stats->MessagesReceived >= 2); // Hello and Input
		CHECK(stats->MessagesSent >= 4);     // Welcome, Ready, Score, Tick
		CHECK(stats->BytesSent > 0);
		CHECK_FALSE(pair.Server.GetStats(9).has_value());

		// Wrong directions and roles are refused at the call.
		CHECK(pair.Client.Send(3, MakeMessage("X"), true).IsError());
		CHECK(pair.Server.Send(ServerPeerId, MakeMessage("X"), true).IsError());
		CHECK(pair.Server.Send(7, MakeMessage("X"), true).IsError());
		CHECK(pair.Client.Broadcast(MakeMessage("X"), true).IsError());
		CHECK(pair.Server.Send(1, MakeMessage(""), true).IsError());
		NetworkSessionSettings small = TestSettings();
		small.MaxMessageSize = 256;
		ConnectedPair limited(small);
		const Result<void> tooBig = limited.Server.Send(1, MakeMessage("Big", Value::String(std::string(200, 'x'))), true);
		CHECK(tooBig.IsOk());
		const Value twoStrings = Value::Array({ Value::String(std::string(200, 'x')), Value::String(std::string(200, 'y')) });
		const Result<void> overLimit = limited.Server.Send(1, MakeMessage("Big", twoStrings), true);
		REQUIRE(overLimit.IsError());
		CHECK(overLimit.GetError().find("MaxMessageSize") != std::string::npos);
	}

	TEST_CASE("Network session: a client of another game, version or protocol is refused")
	{
		MemoryNetwork network;
		NetworkSession server(network.CreateTransport());
		Result<uint16_t> port = server.StartServer("127.0.0.1", 0, TestSettings(), false);
		REQUIRE(port.IsOk());

		NetworkSessionSettings other = TestSettings();
		other.GameVersion = "2.0";
		NetworkSession client(network.CreateTransport());
		REQUIRE(client.Connect("127.0.0.1", *port, other).IsOk());
		LogCapture log;
		Pump(client);
		CHECK(Pump(server).Count(NetworkSessionEventType::PeerConnected) == 0);
		CHECK(log.Contains("runs 'Session Test' 2.0", LogLevel::Warning));
		Events refused = Pump(client);
		REQUIRE(refused.Find(NetworkSessionEventType::PeerDisconnected));
		CHECK(refused.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::GameMismatch);
		CHECK(client.IsOffline());

		// A transport that connects with another protocol number is refused before it says anything.
		Scope<MemoryTransport> raw = network.CreateTransport();
		Result<TransportConnection> connection = raw->Connect("127.0.0.1", *port, NetworkProtocolVersion + 1, TransportLimits());
		REQUIRE(connection.IsOk());
		Pump(server);
		bool refusedProtocol = false;
		while (std::optional<TransportEvent> event = raw->Poll(0))
		{
			if (event->Type == TransportEventType::Disconnected)
				refusedProtocol = event->Data == static_cast<uint32_t>(NetworkDisconnectReason::ProtocolMismatch);
		}
		CHECK(refusedProtocol);
		CHECK(server.GetPeers().empty());
	}

	TEST_CASE("Network session: a full server refuses with ServerFull")
	{
		NetworkSessionSettings settings = TestSettings();
		settings.MaxClients = 1;
		ConnectedPair pair(settings);
		NetworkSession late(pair.Network.CreateTransport());
		REQUIRE(late.Connect("127.0.0.1", pair.Port, settings).IsOk());
		Pump(late);
		CHECK(Pump(pair.Server).Count(NetworkSessionEventType::PeerConnected) == 0);
		Events refused = Pump(late);
		REQUIRE(refused.Find(NetworkSessionEventType::PeerDisconnected));
		CHECK(refused.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::ServerFull);
		CHECK(pair.Server.GetPeers().size() == 1);
	}

	TEST_CASE("Network session: malformed data from a client disconnects it with a logged reason")
	{
		MemoryNetwork network;
		NetworkSession server(network.CreateTransport());
		Result<uint16_t> port = server.StartServer("127.0.0.1", 0, TestSettings(), false);
		REQUIRE(port.IsOk());
		const auto connectRaw = [&](MemoryTransport& raw) {
			Result<TransportConnection> connection = raw.Connect("127.0.0.1", *port, NetworkProtocolVersion, TransportLimits());
			REQUIRE(connection.IsOk());
			while (raw.Poll(0))
			{
			}
			return *connection;
		};
		const auto sendHello = [](MemoryTransport& raw, TransportConnection connection) {
			NetworkWriter hello;
			EncodeHello(hello, HelloMessage{ NetworkProtocolVersion, "Session Test", "1.0" });
			REQUIRE(raw.Send(connection, 0, hello.GetData(), true));
		};
		const auto wasDropped = [](MemoryTransport& raw, NetworkDisconnectReason reason) {
			bool dropped = false;
			while (std::optional<TransportEvent> event = raw.Poll(0))
			{
				if (event->Type == TransportEventType::Disconnected && event->Data == static_cast<uint32_t>(reason))
					dropped = true;
			}
			return dropped;
		};

		SUBCASE("garbage after the handshake")
		{
			Scope<MemoryTransport> raw = network.CreateTransport();
			const TransportConnection connection = connectRaw(*raw);
			sendHello(*raw, connection);
			Events joined = Pump(server);
			REQUIRE(joined.Find(NetworkSessionEventType::PeerConnected));
			server.CompleteJoin(1);
			const std::vector<uint8_t> garbage = { static_cast<uint8_t>(NetworkMessageType::Message), 0, 200, 'x' };
			REQUIRE(raw->Send(connection, 0, garbage, true));
			LogCapture log;
			Events dropped = Pump(server);
			REQUIRE(dropped.Find(NetworkSessionEventType::PeerDisconnected));
			CHECK(dropped.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::MalformedData);
			CHECK(log.Contains("client 1 (memory:", LogLevel::Warning));
			CHECK(log.Contains("sent malformed data", LogLevel::Warning));
			CHECK(wasDropped(*raw, NetworkDisconnectReason::MalformedData));
			CHECK(server.GetPeers().empty());
		}
		SUBCASE("a message before Hello")
		{
			Scope<MemoryTransport> raw = network.CreateTransport();
			const TransportConnection connection = connectRaw(*raw);
			NetworkWriter message;
			REQUIRE(EncodeUserMessage(message, MakeMessage("Early"), nullptr, NetworkValueLimits()).IsOk());
			REQUIRE(raw->Send(connection, 0, message.GetData(), true));
			Events events = Pump(server);
			// Scripts never knew this peer: nothing is reported.
			CHECK(events.List.empty());
			CHECK(wasDropped(*raw, NetworkDisconnectReason::MalformedData));
		}
		SUBCASE("messages only servers send, a second Hello, the wrong channel, an empty packet")
		{
			const std::vector<std::vector<uint8_t>> payloads = {
				{ static_cast<uint8_t>(NetworkMessageType::Despawn), 1 },
				{ static_cast<uint8_t>(NetworkMessageType::Hello), 1, 0, 0 },
				{ 250 },
				{},
			};
			for (const std::vector<uint8_t>& payload : payloads)
			{
				Scope<MemoryTransport> raw = network.CreateTransport();
				const TransportConnection connection = connectRaw(*raw);
				sendHello(*raw, connection);
				REQUIRE(raw->Send(connection, 0, payload, true));
				Pump(server);
				CHECK(wasDropped(*raw, NetworkDisconnectReason::MalformedData));
			}
			Scope<MemoryTransport> raw = network.CreateTransport();
			const TransportConnection connection = connectRaw(*raw);
			sendHello(*raw, connection);
			Pump(server);
			NetworkWriter onSnapshotChannel;
			REQUIRE(EncodeUserMessage(onSnapshotChannel, MakeMessage("Wrong"), nullptr, NetworkValueLimits()).IsOk());
			REQUIRE(raw->Send(connection, static_cast<uint8_t>(NetworkChannel::Snapshots), onSnapshotChannel.GetData(), false));
			Pump(server);
			CHECK(wasDropped(*raw, NetworkDisconnectReason::MalformedData));
		}
	}

	TEST_CASE("Network session: a client over the message rate is disconnected")
	{
		ConnectedPair pair;
		// 100 messages per second with one second of burst: the 101st at the same moment is too many.
		for (int i = 0; i < 100; i++)
			REQUIRE(pair.Client.Send(ServerPeerId, MakeMessage("Spam"), true).IsOk());
		Events allowed{ pair.Server.Update(0.0) };
		CHECK(allowed.Count(NetworkSessionEventType::Message) == 100);
		// Half a second later fifty more fit.
		for (int i = 0; i < 50; i++)
			REQUIRE(pair.Client.Send(ServerPeerId, MakeMessage("Spam"), true).IsOk());
		CHECK(Events{ pair.Server.Update(0.5) }.Count(NetworkSessionEventType::Message) == 50);
		REQUIRE(pair.Client.Send(ServerPeerId, MakeMessage("Spam"), true).IsOk());
		LogCapture log;
		Events limited{ pair.Server.Update(0.5) };
		REQUIRE(limited.Find(NetworkSessionEventType::PeerDisconnected));
		CHECK(limited.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::RateLimited);
		CHECK(log.Contains("more than 100 messages per second", LogLevel::Warning));
		Events atClient = Pump(pair.Client);
		REQUIRE(atClient.Find(NetworkSessionEventType::PeerDisconnected));
		CHECK(atClient.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::RateLimited);
	}

	TEST_CASE("Network session: a connection that never says Hello times out")
	{
		MemoryNetwork network;
		NetworkSession server(network.CreateTransport());
		Result<uint16_t> port = server.StartServer("127.0.0.1", 0, TestSettings(), false);
		REQUIRE(port.IsOk());
		Scope<MemoryTransport> raw = network.CreateTransport();
		REQUIRE(raw->Connect("127.0.0.1", *port, NetworkProtocolVersion, TransportLimits()).IsOk());
		server.Update(10.0);
		server.Update(14.9);
		bool dropped = false;
		while (std::optional<TransportEvent> event = raw->Poll(0))
			dropped = dropped || event->Type == TransportEventType::Disconnected;
		CHECK_FALSE(dropped);
		LogCapture log;
		server.Update(15.1);
		CHECK(log.Contains("no valid Hello within 5 s", LogLevel::Warning));
		while (std::optional<TransportEvent> event = raw->Poll(0))
			dropped = dropped || (event->Type == TransportEventType::Disconnected && event->Data == static_cast<uint32_t>(NetworkDisconnectReason::HandshakeTimeout));
		CHECK(dropped);
	}

	TEST_CASE("Network session: malformed data from the server disconnects the client")
	{
		MemoryNetwork network;
		Scope<MemoryTransport> raw = network.CreateTransport();
		REQUIRE(raw->Listen("127.0.0.1", 0, 4, TransportLimits()).IsOk());
		NetworkSession client(network.CreateTransport());
		REQUIRE(client.Connect("127.0.0.1", raw->GetPort(), TestSettings()).IsOk());
		Pump(client);
		TransportConnection connection = NoTransportConnection;
		while (std::optional<TransportEvent> event = raw->Poll(0))
		{
			if (event->Type == TransportEventType::Connected)
				connection = event->Connection;
		}
		REQUIRE(connection != NoTransportConnection);
		// A spawn before any Welcome.
		NetworkWriter spawn;
		EncodeSpawn(spawn, SpawnMessage{ 1, UUID(5), 0, {} });
		REQUIRE(raw->Send(connection, 0, spawn.GetData(), true));
		LogCapture log;
		Events events = Pump(client);
		REQUIRE(events.Find(NetworkSessionEventType::PeerDisconnected));
		CHECK(events.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::MalformedData);
		CHECK(log.Contains("the server sent malformed data (a Spawn message before Welcome)", LogLevel::Warning));
		CHECK(client.IsOffline());
	}

	TEST_CASE("Network session: a host's local client connects and receives what the server sends")
	{
		MemoryNetwork network;
		NetworkSession host(network.CreateTransport());
		REQUIRE(host.StartServer("127.0.0.1", 0, TestSettings(), true).IsOk());
		CHECK(host.GetRole() == NetworkRole::Host);
		CHECK(host.IsServer());
		CHECK(host.IsClient());
		Events first = Pump(host);
		REQUIRE(first.Find(NetworkSessionEventType::PeerConnected));
		CHECK(first.Find(NetworkSessionEventType::PeerConnected)->Peer == ServerPeerId);
		CHECK(host.GetPeers() == std::vector<NetworkPeerId>{ 0 });
		CHECK(host.GetStats(ServerPeerId).has_value());

		REQUIRE(host.Send(ServerPeerId, MakeMessage("ToSelf", Value::Int(1)), true).IsOk());
		REQUIRE(host.Broadcast(MakeMessage("All", Value::Int(2)), false).IsOk());
		Events local = Pump(host);
		REQUIRE(local.Count(NetworkSessionEventType::Message) == 2);
		CHECK(local.List[0].Message.Name == "ToSelf");
		CHECK(local.List[1].Message.Name == "All");
		CHECK(local.List[1].Peer == ServerPeerId);
		CHECK(host.Kick(ServerPeerId).IsError());
	}

	TEST_CASE("Network session: kicks and shutdowns reach the client with their reason")
	{
		{
			ConnectedPair pair;
			REQUIRE(pair.Server.Kick(1).IsOk());
			Events atServer = Pump(pair.Server);
			REQUIRE(atServer.Find(NetworkSessionEventType::PeerDisconnected));
			CHECK(atServer.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::Kicked);
			Events atClient = Pump(pair.Client);
			REQUIRE(atClient.Find(NetworkSessionEventType::PeerDisconnected));
			CHECK(atClient.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::Kicked);
			CHECK(pair.Server.Kick(1).IsError());
		}
		{
			ConnectedPair pair;
			pair.Server.Stop(NetworkDisconnectReason::ServerShutdown, 0);
			CHECK(pair.Server.IsOffline());
			Events atClient = Pump(pair.Client);
			REQUIRE(atClient.Find(NetworkSessionEventType::PeerDisconnected));
			CHECK(atClient.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::ServerShutdown);
			CHECK(pair.Client.IsOffline());
			// A connection to a port nobody listens on fails.
			REQUIRE(pair.Client.Connect("127.0.0.1", 1, TestSettings()).IsOk());
			Events failed = Pump(pair.Client);
			REQUIRE(failed.Find(NetworkSessionEventType::PeerDisconnected));
			CHECK(failed.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::ConnectFailed);
		}
	}

	TEST_CASE("Network session: a second role is refused while one runs")
	{
		ConnectedPair pair;
		CHECK(pair.Server.StartServer("127.0.0.1", 0, TestSettings(), false).IsError());
		CHECK(pair.Client.Connect("127.0.0.1", pair.Port, TestSettings()).IsError());
		MemoryNetwork network;
		NetworkSession offline(network.CreateTransport());
		CHECK(offline.Send(ServerPeerId, MakeMessage("X"), true).IsError());
		CHECK(offline.GetPeers().empty());
		CHECK(offline.GetPort() == 0);
		CHECK_FALSE(offline.GetLocalPeer().has_value());
	}

	TEST_CASE("Network transport: a client of a server on this machine binds 127.0.0.1 only")
	{
		// Neither side listens on every network, which would raise a firewall prompt.
		Scope<NetworkTransport> server = CreateUdpTransport();
		CHECK(server->GetLocalAddress().empty());
		REQUIRE(server->Listen("127.0.0.1", 0, 1, TransportLimits()).IsOk());
		CHECK(server->GetLocalAddress() == "127.0.0.1:" + std::to_string(server->GetPort()));
		Scope<NetworkTransport> client = CreateUdpTransport();
		REQUIRE(client->Connect("127.0.0.1", server->GetPort(), NetworkProtocolVersion, TransportLimits()).IsOk());
		const std::string local = client->GetLocalAddress();
		CHECK(local.starts_with("127.0.0.1:"));
		CHECK(local != "127.0.0.1:0");
		client->Close();
		CHECK(client->GetLocalAddress().empty());
	}

	TEST_CASE("Network session: what piled up during a stall is not a flood")
	{
		// A client sending steadily while the server stalled (a paused editor answering with KeepAlive, a slow
		// frame): its backlog is handled in one update and fits the burst of the stall's length.
		ConnectedPair pair;
		CHECK(Events{ pair.Server.Update(10.0) }.Count(NetworkSessionEventType::Message) == 0);
		for (int i = 0; i < 300; i++)
			REQUIRE(pair.Client.Send(ServerPeerId, MakeMessage("Step"), true).IsOk());
		Events backlog{ pair.Server.Update(15.0) };
		CHECK(backlog.Count(NetworkSessionEventType::Message) == 300);
		CHECK_FALSE(backlog.Find(NetworkSessionEventType::PeerDisconnected));
		// The rate still holds over time: the same backlog right afterwards is a flood.
		for (int i = 0; i < 300; i++)
			REQUIRE(pair.Client.Send(ServerPeerId, MakeMessage("Step"), true).IsOk());
		LogCapture log;
		Events flood{ pair.Server.Update(15.1) };
		REQUIRE(flood.Find(NetworkSessionEventType::PeerDisconnected));
		CHECK(flood.Find(NetworkSessionEventType::PeerDisconnected)->Reason == NetworkDisconnectReason::RateLimited);
		CHECK(flood.Count(NetworkSessionEventType::Message) == 100);
	}

	TEST_CASE("Network session: peer IDs wrap around past 0 and the IDs in use")
	{
		MemoryNetwork network;
		NetworkSession server(network.CreateTransport());
		Result<uint16_t> port = server.StartServer("127.0.0.1", 0, TestSettings(), false);
		REQUIRE(port.IsOk());
		const auto join = [&](NetworkSession& client) {
			REQUIRE(client.Connect("127.0.0.1", *port, TestSettings()).IsOk());
			Pump(client);
			Events joined = Pump(server);
			REQUIRE(joined.Find(NetworkSessionEventType::PeerConnected));
			const NetworkPeerId peer = joined.Find(NetworkSessionEventType::PeerConnected)->Peer;
			server.CompleteJoin(peer);
			return peer;
		};
		server.SetNextPeerId(UINT32_MAX);
		NetworkSession first(network.CreateTransport());
		CHECK(join(first) == UINT32_MAX);
		// Then 1, never 0: a client with ID 0 would pass for the server (ownership, kicks).
		NetworkSession second(network.CreateTransport());
		CHECK(join(second) == 1u);
		// IDs still in use are skipped.
		server.SetNextPeerId(UINT32_MAX);
		NetworkSession third(network.CreateTransport());
		CHECK(join(third) == 2u);
		CHECK(server.GetPeers() == std::vector<NetworkPeerId>{ 1u, 2u, UINT32_MAX });
	}

	TEST_CASE("Network transport: KeepAlive acknowledges and keeps the events for the next Poll")
	{
		// A paused game only calls KeepAlive: its peers' reliable data is acknowledged (so they never time
		// out), and nothing they sent is lost or delivered early.
		Scope<NetworkTransport> server = CreateUdpTransport();
		REQUIRE(server->Listen("127.0.0.1", 0, 2, TransportLimits()).IsOk());
		Scope<NetworkTransport> client = CreateUdpTransport();
		Result<TransportConnection> connection = client->Connect("127.0.0.1", server->GetPort(), NetworkProtocolVersion, TransportLimits());
		REQUIRE(connection.IsOk());
		// Connected on both sides first: ENet takes data only from a connection whose event was delivered.
		bool connected = false;
		bool accepted = false;
		REQUIRE(RunUntil([&]() { return connected && accepted; }, [&]() {
			while (std::optional<TransportEvent> event = server->Poll(0))
				accepted = accepted || event->Type == TransportEventType::Connected;
			while (std::optional<TransportEvent> event = client->Poll(1))
				connected = connected || event->Type == TransportEventType::Connected;
		}, 2000));
		REQUIRE(client->Send(*connection, 0, std::vector<uint8_t>(100, 7), true));
		client->Flush();
		CHECK(client->GetStatistics(*connection)->ReliableBytesInFlight == 100);
		const auto acknowledged = [&]() { return client->GetStatistics(*connection)->ReliableBytesInFlight == 0; };
		REQUIRE(RunUntil(acknowledged, [&]() {
			server->KeepAlive();
			while (client->Poll(1))
			{
			}
		}, 2000));
		std::optional<TransportEvent> kept;
		REQUIRE(RunUntil([&]() { return kept.has_value(); }, [&]() { kept = server->Poll(1); }, 2000));
		CHECK(kept->Type == TransportEventType::Received);
		CHECK(kept->Payload == std::vector<uint8_t>(100, 7));
	}

	TEST_CASE("Network transport: large unreliable packets travel as unreliable fragments")
	{
		Scope<NetworkTransport> server = CreateUdpTransport();
		REQUIRE(server->Listen("127.0.0.1", 0, 2, TransportLimits()).IsOk());
		Scope<NetworkTransport> client = CreateUdpTransport();
		Result<TransportConnection> connection = client->Connect("127.0.0.1", server->GetPort(), NetworkProtocolVersion, TransportLimits());
		REQUIRE(connection.IsOk());
		bool connected = false;
		REQUIRE(RunUntil([&]() { return connected; }, [&]() {
			while (server->Poll(0))
			{
			}
			while (std::optional<TransportEvent> event = client->Poll(1))
				connected = connected || event->Type == TransportEventType::Connected;
		}, 2000));
		// Larger than a datagram, unreliable: no fragment waits for an acknowledgement (as reliable fragments,
		// ENet would retransmit them and hold up the channel), and the packet arrives whole.
		const std::vector<uint8_t> big(8000, 3);
		REQUIRE(client->Send(*connection, static_cast<uint8_t>(NetworkChannel::Unreliable), big, false));
		client->Flush();
		CHECK(client->GetStatistics(*connection)->ReliableBytesInFlight == 0);
		std::optional<size_t> received;
		REQUIRE(RunUntil([&]() { return received.has_value(); }, [&]() {
			while (std::optional<TransportEvent> event = server->Poll(1))
			{
				if (event->Type == TransportEventType::Received)
					received = event->Payload.size();
			}
			while (client->Poll(0))
			{
			}
		}, 2000));
		CHECK(*received == big.size());
		// A reliable one stays on the books until it is acknowledged.
		REQUIRE(client->Send(*connection, static_cast<uint8_t>(NetworkChannel::Reliable), big, true));
		client->Flush();
		CHECK(client->GetStatistics(*connection)->ReliableBytesInFlight > 0);
	}

	TEST_CASE("Network session: a server and a client talk over UDP on 127.0.0.1")
	{
		NetworkSession server(CreateUdpTransport());
		Result<uint16_t> port = server.StartServer("127.0.0.1", 0, TestSettings(), false);
		REQUIRE_MESSAGE(port.IsOk(), (port.IsOk() ? std::string() : port.GetError()));
		REQUIRE(*port != 0);
		// A second server on the same port fails instead of sharing it.
		NetworkSession clash(CreateUdpTransport());
		CHECK(clash.StartServer("127.0.0.1", *port, TestSettings(), false).IsError());

		NetworkSession client(CreateUdpTransport());
		REQUIRE(client.Connect("127.0.0.1", *port, TestSettings()).IsOk());
		std::vector<NetworkSessionEvent> serverEvents;
		std::vector<NetworkSessionEvent> clientEvents;
		// Each update waits up to 1 ms for a datagram instead of spinning; nothing sleeps.
		const auto pump = [&]() {
			for (NetworkSessionEvent& event : server.Update(0.0, 1))
			{
				if (event.Type == NetworkSessionEventType::PeerConnected)
					server.CompleteJoin(event.Peer);
				serverEvents.push_back(std::move(event));
			}
			for (NetworkSessionEvent& event : client.Update(0.0, 1))
				clientEvents.push_back(std::move(event));
		};
		REQUIRE(RunUntil([&]() { return client.IsConnected(); }, pump, 2000));
		CHECK(client.GetLocalPeer() == 1u);

		REQUIRE(client.Send(ServerPeerId, MakeMessage("Ping", Value::String("hello")), true).IsOk());
		const auto serverGotPing = [&]() {
			return std::any_of(serverEvents.begin(), serverEvents.end(), [](const NetworkSessionEvent& event) { return event.Type == NetworkSessionEventType::Message && event.Message.Name == "Ping"; });
		};
		REQUIRE(RunUntil(serverGotPing, pump, 2000));
		REQUIRE(server.Send(1, MakeMessage("Pong", Value::Int(7)), false).IsOk());
		const auto clientGotPong = [&]() {
			return std::any_of(clientEvents.begin(), clientEvents.end(), [](const NetworkSessionEvent& event) { return event.Type == NetworkSessionEventType::Message && event.Message.Data == Value::Int(7); });
		};
		REQUIRE(RunUntil(clientGotPong, pump, 2000));
		CHECK(server.GetStats(1)->BytesReceived > 0);

		// A graceful shutdown reaches the client with its reason, not as a timeout.
		server.Stop(NetworkDisconnectReason::ServerShutdown);
		const auto clientLeft = [&]() { return client.IsOffline(); };
		REQUIRE(RunUntil(clientLeft, [&]() { clientEvents = client.Update(0.0, 1); }, 2000));
		REQUIRE_FALSE(clientEvents.empty());
		CHECK(clientEvents.back().Type == NetworkSessionEventType::PeerDisconnected);
		CHECK(clientEvents.back().Reason == NetworkDisconnectReason::ServerShutdown);
	}
}
