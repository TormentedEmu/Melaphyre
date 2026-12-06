#include <doctest/doctest.h>

#include "Networking/NetworkTestUtils.h"
#include "Runtime/GameTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// Sample games whose self-test needs more than one game player (Scripts/test.py "Sample games" runs the
// others with the game player directly). Not part of the unit run: `Melaphyre-Tests --test-suite=SampleGames*`
// (CTest "Sample games: NetArena").

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	bool Contains(const ProcessResult& result, std::string_view text)
	{
		return result.StdOut.find(text) != std::string::npos || result.StdErr.find(text) != std::string::npos;
	}

}

TEST_SUITE("SampleGames")
{
	TEST_CASE("Sample games: NetArena's dedicated server and its client pass the self-test in two processes")
	{
		const std::string project = FileSystem::ToUTF8(std::filesystem::path(MP_SOURCE_DIR) / "Projects" / "NetArena" / "NetArena.mproj");
		// One short run first, so what the project keeps in Library/ exists before two processes read it.
		const ProcessResult prepared = RunRuntime({ "--project", project, "--no-graphics", "--frames", "1" });
		INFO("Preparing run: " << prepared.StdOut << prepared.StdErr);
		REQUIRE(prepared.ExitCode == 0);

		// A port both processes know; both run at 60 frames per second, so the self-test's game-time
		// timeouts are about real seconds while the other process starts.
		const std::string port = std::to_string(ReserveLoopbackPort());
		const std::vector<std::string> common = { "--project", project, "--scene", "Assets/Scenes/SelfTest.scene", "--test", "--no-graphics", "--frame-rate", "60", "--timeout-frames", "18000" };
		std::vector<std::string> serverArguments = common;
		serverArguments.insert(serverArguments.end(), { "--server", "--port", port });
		std::vector<std::string> clientArguments = common;
		clientArguments.insert(clientArguments.end(), { "--connect", "127.0.0.1:" + port, "--quit-on-disconnect" });

		const std::filesystem::path runtime = GetRuntimeExecutable();
		Result<ProcessResult> server = Error("not run");
		Result<ProcessResult> client = Error("not run");
		std::thread serverThread([&]() { server = Process::Run(runtime, serverArguments, runtime.parent_path(), std::chrono::seconds(600)); });
		std::thread clientThread([&]() { client = Process::Run(runtime, clientArguments, runtime.parent_path(), std::chrono::seconds(600)); });
		serverThread.join();
		clientThread.join();
		REQUIRE_MESSAGE(server.IsOk(), (server.IsOk() ? std::string() : server.GetError()));
		REQUIRE_MESSAGE(client.IsOk(), (client.IsOk() ? std::string() : client.GetError()));
		INFO("Server: " << server->StdOut << server->StdErr);
		INFO("Client: " << client->StdOut << client->StdErr);
		CHECK_FALSE(server->TimedOut);
		CHECK_FALSE(client->TimedOut);
		CHECK(server->ExitCode == 0);
		CHECK(client->ExitCode == 0);
		CHECK(Contains(*server, "Player 1 joined"));
		CHECK(Contains(*server, "Self-test (server): 0 failure(s)"));
		CHECK(Contains(*client, "Self-test (client): 0 failure(s)"));
		CHECK(Contains(*client, "The connection to the server ended (ServerShutdown)"));
	}
}
