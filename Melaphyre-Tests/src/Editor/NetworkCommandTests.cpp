#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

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
#include <thread>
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
		// Agents run Play mode paused between commands; the other processes must not time out meanwhile.
		Tests::EditorFixture fixture;
		fixture.Call("play.start", Json{ { "paused", true } });
		const Json server = fixture.Call("network.start", Json{ { "mode", "server" }, { "port", 0 }, { "address", "127.0.0.1" } });
		NetworkSystem* network = NetworkSystem::Get(fixture.GetEditor().GetActiveScene());
		REQUIRE(network);
		MessageRecorder recorder;
		network->AddEventHandler(recorder);

		// A client that gives up after one second without an answer.
		NetworkSessionSettings settings;
		settings.GameName = fixture.GetEditor().GetProject()->GetSettings().Name;
		settings.GameVersion = fixture.GetEditor().GetProject()->GetSettings().Version;
		settings.TimeoutSeconds = 1;
		NetworkSession client(CreateUdpTransport());
		REQUIRE(client.Connect("127.0.0.1", static_cast<uint16_t>(server["port"].get<int>()), settings).IsOk());
		REQUIRE(StepUntil(fixture, [&]() {
			client.Update(0.0, 1);
			return client.IsConnected();
		}, 2000));
		REQUIRE(client.Send(ServerPeerId, UserMessage{ 0, "Hello", Value::Int(1) }, true).IsOk());
		client.Flush();

		// Three seconds (at least) of editor frames without a play frame: the editor only answers.
		const uint64_t frame = fixture.GetEditor().GetPlayFrame();
		const auto start = std::chrono::steady_clock::now();
		while (std::chrono::steady_clock::now() - start < std::chrono::seconds(3))
		{
			client.Update(0.0, 1);
			fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
		}
		CHECK(client.IsConnected());
		CHECK(fixture.GetEditor().GetPlayFrame() == frame);
		CHECK(recorder.Names.empty());
		CHECK(fixture.GetEditor().HasNetworkSession());

		// The message waited for the next frame.
		CHECK(StepUntil(fixture, [&]() { return !recorder.Names.empty(); }, 100));
		CHECK(recorder.Names == std::vector<std::string>{ "Hello" });
		network->RemoveEventHandler(recorder);
		client.Stop(NetworkDisconnectReason::Disconnected);
		fixture.Call("play.stop");
		CHECK_FALSE(fixture.GetEditor().HasNetworkSession());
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
		// Leaving Play mode ends the session; the client ends its run (--quit-on-disconnect). The deadline
		// only bounds a failure.
		fixture.Call("play.stop");
		const ProcessID pid = static_cast<ProcessID>(launched["pid"].get<uint64_t>());
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
		while (Process::IsProcessAlive(pid) && std::chrono::steady_clock::now() < deadline)
			std::this_thread::yield();
		REQUIRE_FALSE(Process::IsProcessAlive(pid));
		Result<std::string> log = FileSystem::ReadText(FileSystem::FromUTF8(launched["logFile"].get<std::string>()));
		REQUIRE(log.IsOk());
		INFO("Client log: " << *log);
		CHECK(log->find("Network: connected as client 1") != std::string::npos);
		CHECK(log->find("The connection to the server ended (ServerShutdown)") != std::string::npos);
	}
}
