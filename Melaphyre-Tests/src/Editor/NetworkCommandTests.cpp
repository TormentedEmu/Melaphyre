#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Networking/NetworkTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Networking/NetworkSession.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Networking/NetworkTransport.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <chrono>
#include <functional>
#include <string>
#include <vector>

// network.*: the play scene's session through the command layer, and a second game process that joins
// it (Docs/Design/Networking.md §8.3). Sessions bind 127.0.0.1 on free ports.

using namespace Melaphyre;

namespace {

	// Steps play frames until `done` (bounded); each network tick may wait 1 ms for a datagram.
	bool StepUntil(Tests::EditorFixture& fixture, const std::function<bool()>& done, int maxSteps)
	{
		if (NetworkSystem* network = NetworkSystem::Get(fixture.GetEditor().GetActiveScene()))
			network->SetPollWait(1);
		for (int i = 0; i < maxSteps; i++)
		{
			if (done())
				return true;
			fixture.Call("play.step", Json{ { "frames", 1 } });
		}
		return done();
	}

	class MessageRecorder final : public INetworkEventHandler
	{
	public:
		void OnPeerConnected(NetworkPeerId) override {}
		void OnPeerDisconnected(NetworkPeerId, NetworkDisconnectReason) override {}
		void OnNetworkMessage(NetworkPeerId, const std::string& name, const Value&, entt::entity) override { Names.push_back(name); }

		std::vector<std::string> Names;
	};

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: network commands run the play scene's session")
	{
		Tests::EditorFixture fixture;
		Json status = fixture.Call("network.status");
		CHECK(status["playing"] == false);
		CHECK(status["state"] == "Offline");
		CHECK(status["peers"].empty());
		fixture.Fail("network.start", Json::object(), ErrorCode::WrongPlayMode);
		fixture.Fail("network.disconnect", Json::object(), ErrorCode::WrongPlayMode);

		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Fail("network.start", Json{ { "port", 70000 } }, ErrorCode::InvalidParams);
		fixture.Fail("network.start", Json{ { "address", "localhost" } }, ErrorCode::NetworkError);
		status = fixture.Call("network.start", Json{ { "mode", "host" }, { "port", 0 }, { "address", "127.0.0.1" } });
		CHECK(status["state"] == "Host");
		CHECK(status["port"].get<int>() > 0);
		CHECK(status["localPeer"] == 0);
		fixture.Call("play.step", Json{ { "frames", 2 } });
		status = fixture.Call("network.status");
		REQUIRE(status["peers"].size() == 1);
		CHECK(status["peers"][0]["peer"] == 0);
		CHECK(status["peers"][0]["rtt"] == 0);
		CHECK(status["tick"].get<int>() > 0);
		fixture.Fail("network.connect", Json{ { "address", "127.0.0.1" }, { "port", 7777 } }, ErrorCode::NetworkError);

		status = fixture.Call("network.disconnect");
		CHECK(status["state"] == "Offline");
		CHECK(status["lastDisconnect"] == "Disconnected");
		// A client attempt: Connecting until a server answers (none does here).
		status = fixture.Call("network.connect", Json{ { "address", "127.0.0.1" }, { "port", 9 } });
		CHECK(status["state"] == "Connecting");
		fixture.Call("play.stop");
		CHECK(fixture.Call("network.status")["state"] == "Offline");
	}

	TEST_CASE("Editor: a paused play scene keeps its network session, and what arrives waits for the next frame")
	{
		// Agents run Play mode paused between commands: the peers must not time out meanwhile, and a steady
		// stream that piles up during the pause is no flood. (The UDP transport's KeepAlive acknowledges
		// for real: Networking suite, "KeepAlive acknowledges".)
		Tests::MemoryNetwork memory;
		Tests::EditorFixture fixture;
		fixture.Call("play.start", Json{ { "paused", true } });
		NetworkSystem* network = NetworkSystem::Get(fixture.GetEditor().GetActiveScene());
		REQUIRE(network);
		Tests::MemoryTransport* serverTransport = nullptr;
		network->SetTransportFactory([&]() -> Scope<NetworkTransport> {
			Scope<Tests::MemoryTransport> transport = memory.CreateTransport();
			serverTransport = transport.get();
			return transport;
		});
		double now = 100.0;
		network->SetSessionClock([&now]() { return now; });
		const Json server = fixture.Call("network.start", Json{ { "mode", "server" }, { "port", 0 }, { "address", "127.0.0.1" } });
		REQUIRE(serverTransport);
		MessageRecorder recorder;
		network->AddEventHandler(recorder);
		NetworkSessionSettings settings;
		settings.GameName = fixture.GetEditor().GetProject()->GetSettings().Name;
		settings.GameVersion = fixture.GetEditor().GetProject()->GetSettings().Version;
		NetworkSession client(memory.CreateTransport());
		REQUIRE(client.Connect("127.0.0.1", static_cast<uint16_t>(server["port"].get<int>()), settings).IsOk());
		REQUIRE(StepUntil(fixture, [&]() {
			(void)client.Update(0.0);
			return client.IsConnected();
		}, 20));

		// Five seconds of editor frames without a play frame, the client sending once a frame: the editor
		// answers its peers and delivers nothing.
		const uint64_t frame = fixture.GetEditor().GetPlayFrame();
		const size_t keepAlives = serverTransport->GetKeepAliveCount();
		for (int i = 0; i < 300; i++)
		{
			REQUIRE(client.Send(ServerPeerId, UserMessage{ 0, "Step", Value::Int(i) }, true).IsOk());
			fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
			now += 1.0 / 60.0;
		}
		CHECK(serverTransport->GetKeepAliveCount() == keepAlives + 300);
		CHECK(fixture.GetEditor().GetPlayFrame() == frame);
		CHECK(recorder.Names.empty());
		CHECK(fixture.GetEditor().HasNetworkSession());

		// The next frame delivers the whole backlog: more than a second's worth of messages, but no flood.
		fixture.Call("play.step", Json{ { "frames", 1 } });
		CHECK(recorder.Names.size() == 300);
		CHECK(network->GetPeers() == std::vector<NetworkPeerId>{ 1 });
		network->RemoveEventHandler(recorder);
		client.Stop(NetworkDisconnectReason::Disconnected, 0);
		fixture.Call("play.stop");
		CHECK_FALSE(fixture.GetEditor().HasNetworkSession());
	}

	TEST_CASE("Editor: network.launchClient refuses an address with a port, and a port it does not know")
	{
		Tests::EditorFixture fixture;
		fixture.Fail("network.launchClient", Json{ { "address", "127.0.0.1:7777" } }, ErrorCode::InvalidParams);
		fixture.Fail("network.launchClient", Json{ { "address", "bad host" } }, ErrorCode::InvalidParams);
		// Port 0 in the project and no server in Play mode: no port to connect to.
		fixture.Call("project.setSettings", Json{ { "settings", { { "Network", { { "Port", 0 } } } } } });
		fixture.Fail("network.launchClient", Json::object(), ErrorCode::InvalidParams);
	}

	TEST_CASE("Editor: network.launchClient starts a game process that joins the play scene's server")
	{
		Tests::EditorFixture fixture;
		fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Main.scene" } });
		fixture.Call("play.start", Json{ { "paused", true } });
		const Json server = fixture.Call("network.start", Json{ { "mode", "server" }, { "port", 0 }, { "address", "127.0.0.1" } });
		const Json launched = fixture.Call("network.launchClient", Json{ { "frames", 3000 } });
		INFO("Launched: " << launched.dump());
		CHECK(launched["pid"].get<uint64_t>() > 0);
		const std::string arguments = launched["arguments"].dump();
		CHECK(arguments.find(fmt::format("127.0.0.1:{}", server["port"].get<int>())) != std::string::npos);
		CHECK(arguments.find("--quit-on-disconnect") != std::string::npos);
		CHECK(arguments.find("Assets/Scenes/Main.scene") != std::string::npos);

		// The process starts its engine first: allow it seconds of frames.
		const auto joined = [&]() { return fixture.Call("network.status")["peers"].size() == 1; };
		REQUIRE(StepUntil(fixture, joined, 20'000));
		CHECK(fixture.Call("network.status")["peers"][0]["peer"] == 1);
		// Leaving Play mode ends the session; the client ends its run (--quit-on-disconnect). An operating-
		// system wait: the timeout only bounds a failure.
		fixture.Call("play.stop");
		REQUIRE(Process::WaitForExit(static_cast<ProcessID>(launched["pid"].get<uint64_t>()), std::chrono::seconds(120)));
		Result<std::string> log = FileSystem::ReadText(FileSystem::FromUTF8(launched["logFile"].get<std::string>()));
		REQUIRE(log.IsOk());
		INFO("Client log: " << *log);
		CHECK(log->find("Network: connected as client 1") != std::string::npos);
		CHECK(log->find("The connection to the server ended (ServerShutdown)") != std::string::npos);
	}
}
