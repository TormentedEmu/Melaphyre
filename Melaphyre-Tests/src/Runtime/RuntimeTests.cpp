#include <doctest/doctest.h>

#include "Networking/NetworkTestUtils.h"
#include "Runtime/GameTestUtils.h"

#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Debug/ProfileCaptureFile.h"
#include "Melaphyre/Engine/VerificationReport.h"
#include "Melaphyre/Networking/NetworkTransport.h"
#include "Melaphyre/Scripting/Debug/DebugAdapterFraming.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// The game player as a process (Melaphyre-Runtime, Docs/Architecture.md §4.16): every test writes a
// small project, runs it headless with --project and checks the exit code and the output.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// Quits with `code` on the frame `frames` (both script properties).
	constexpr std::string_view QuitScript = R"(local Quitter = {}
Quitter.Properties = { frames = { type = "Int", default = 3 }, code = { type = "Int", default = 0 } }
function Quitter:OnStart() self.count = 0 end
function Quitter:OnUpdate(dt)
	self.count = self.count + 1
	if self.count == self.frames then Application.Quit(self.code) end
end
return Quitter
)";

	// Raises an error in its first update (a script fault).
	constexpr std::string_view FaultScript = R"(local Faulty = {}
function Faulty:OnUpdate(dt) error("deliberate fault") end
return Faulty
)";

	// Does nothing: the scene keeps running.
	constexpr std::string_view IdleScript = R"(local Idle = {}
function Idle:OnUpdate(dt) end
return Idle
)";

	bool Contains(const ProcessResult& result, std::string_view text)
	{
		return result.StdOut.find(text) != std::string::npos || result.StdErr.find(text) != std::string::npos;
	}

	// A networked player prefab and a script that plays both roles: the server spawns a player for each
	// client and walks it to x = 3; the client waits until its interpolated copy arrives there, reports
	// its checks to the server, and the server quits with the client's failure count.
	constexpr std::string_view PlayerPrefab = R"(FileVersion: 1
Prefab: Player
Entities:
  - Entity: 9001
    EntityInfo: { Name: Player }
    Transform: { Translation: [0, 0, 0] }
    NetworkIdentity: { DestroyWithOwner: true }
    NetworkTransform: { SyncPosition: true, SyncRotation: true }
)";

	constexpr std::string_view DuoScript = R"lua(local Duo = {}
Duo.Properties = { player = { type = "Prefab" } }
function Duo:OnStart() self.reported = false end
function Duo:OnPeerConnected(peer)
	if Network.isServer then self.spawned = Network.Spawn(self.player, Vec3(0, 0, 0), nil, peer) end
end
function Duo:OnNetworkMessage(peer, name, data)
	if Network.isServer and name == "Report" then
		print("the client reported", data.failures, "failure(s)")
		Application.Quit(data.failures)
	end
end
function Duo:OnUpdate(dt)
	if Network.isServer and self.spawned then
		local p = self.spawned.transform.position
		if p.x < 3 then self.spawned.transform.position = Vec3(math.min(p.x + 0.1, 3), 0, 0) end
	end
	if Network.isClient and Network.isConnected and not self.reported then
		local copy = Scene.FindEntityByName("Player")
		if copy and copy.transform.position.x > 2.95 then
			local failures = 0
			if not copy:GetComponent("NetworkIdentity"):IsOwner() then failures = failures + 1 end
			if Network.localPeer ~= 1 then failures = failures + 1 end
			Network.Send(0, "Report", { failures = failures })
			self.reported = true
		end
	end
end
return Duo
)lua";

}

TEST_SUITE("Runtime")
{
	TEST_CASE("Runtime: Application.Quit sets the exit code of a headless run")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Quitter.lua", QuitScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Quitter.lua", "{ frames: 4, code: 3 }");
		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "100" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 3);
		CHECK(Contains(result, "Application.Quit(3) was called"));
		CHECK(Contains(result, "shut down after 4 frame(s)"));
	}

	TEST_CASE("Runtime: a clean headless run exits 0 after --frames and a script fault fails it")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Idle.lua", IdleScript);
		project.Write("Assets/Scripts/Faulty.lua", FaultScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Idle.lua");
		project.WriteScriptScene("Faulty", "Assets/Scripts/Faulty.lua");

		const ProcessResult clean = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "5" });
		INFO(clean.StdOut << clean.StdErr);
		CHECK(clean.ExitCode == 0);
		CHECK(Contains(clean, "shut down after 5 frame(s)"));

		const ProcessResult faulty = RunRuntime({ "--project", project.GetDirectoryText(), "--scene", "Assets/Scenes/Faulty.scene", "--headless", "--frames", "5" });
		INFO(faulty.StdOut << faulty.StdErr);
		CHECK(faulty.ExitCode == 1);
		CHECK(Contains(faulty, "deliberate fault"));
		CHECK(Contains(faulty, "1 engine error(s)"));
	}

	TEST_CASE("Runtime: --profile writes a capture of the game's first frames")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Idle.lua", IdleScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Idle.lua");
		TemporaryDirectory output("RuntimeProfile");
		const std::filesystem::path file = output.GetPath() / "Captures" / "Run.mprof";

		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "30", "--profile", FileSystem::ToUTF8(file), "--profile-frames", "10" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
		CHECK(Contains(result, "Profiler capture of 10 frame(s) written"));
		Result<ProfileCapture> capture = ProfileCaptureFile::Load(file);
		REQUIRE_MESSAGE(capture, (capture ? "" : capture.GetError()));
		CHECK(capture->Frames.size() == 10);
		CHECK(capture->BuildIdentity == GetBuildInfo().Identity);
		bool scripts = false;
		for (const ProfileFrame& frame : capture->Frames)
		{
			CHECK((frame.Flags & ProfileFrameFlags::Game) != 0);
			for (const ProfileSample& sample : frame.Lanes.at(0).Samples)
				scripts = scripts || capture->Scopes.at(sample.Scope).Name == "Idle.OnUpdate";
		}
		CHECK(scripts);

		// A run shorter than the capture writes what it has; Chrome traces on request.
		const std::filesystem::path trace = output.GetPath() / "Short.json";
		const ProcessResult shortRun = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "4", "--profile", FileSystem::ToUTF8(trace), "--profile-format", "chrome" });
		INFO(shortRun.StdOut << shortRun.StdErr);
		CHECK(shortRun.ExitCode == 0);
		Result<std::string> text = FileSystem::ReadText(trace);
		REQUIRE(text);
		CHECK(text->find("\"traceEvents\"") != std::string::npos);

		// Bad options are usage errors.
		CHECK(RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--profile", FileSystem::ToUTF8(file), "--profile-frames", "0" }).ExitCode == 2);
		CHECK(RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--profile-frames", "10" }).ExitCode == 2);
		const ProcessResult format = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--profile", FileSystem::ToUTF8(file), "--profile-format", "pdf" });
		CHECK(format.ExitCode == 2);
		CHECK(Contains(format, "capture or chrome"));
	}

	TEST_CASE("Runtime: a test run counts reported failures, script faults and an unfinished run")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Quitter.lua", QuitScript);
		project.Write("Assets/Scripts/Faulty.lua", FaultScript);
		project.Write("Assets/Scripts/Idle.lua", IdleScript);
		project.Write("Assets/Scenes/Main.scene", R"(FileVersion: 1
Scene: Main
Entities:
  - Entity: 1
    EntityInfo: { Name: Reporter }
    Script:
      Scripts:
        - { Script: !asset Assets/Scripts/Quitter.lua, Properties: { frames: 3, code: 2 } }
        - { Script: !asset Assets/Scripts/Faulty.lua, Properties: { } }
)");
		project.WriteScriptScene("Idle", "Assets/Scripts/Idle.lua");

		// Two failures reported by the game plus one fault.
		const ProcessResult reported = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless" });
		INFO(reported.StdOut << reported.StdErr);
		CHECK(reported.ExitCode == 3);
		CHECK(Contains(reported, "Test run finished: 3 failure(s)"));

		// A game that never quits: one failure when the timeout ends the run.
		const ProcessResult unfinished = RunRuntime({ "--project", project.GetDirectoryText(), "--scene", "Assets/Scenes/Idle.scene", "--test", "--headless", "--timeout-frames", "10" });
		INFO(unfinished.StdOut << unfinished.StdErr);
		CHECK(unfinished.ExitCode == 1);
		CHECK(Contains(unfinished, "did not call Application.Quit within 10 frames"));
		CHECK(Contains(unfinished, "shut down after 10 frame(s)"));
	}

	TEST_CASE("Runtime: test runs have a fixed frame time and seed from the project")
	{
		TestGameProject project("Fixed Step", "Physics:\n  FixedTimestep: 0.02\n");
		project.Write("Assets/Scripts/Clock.lua", R"(local Clock = {}
function Clock:OnStart() self.frames = 0; self.failures = 0; self.first = math.random(1000000) end
function Clock:OnUpdate(dt)
	self.frames = self.frames + 1
	if math.abs(dt - 0.02) > 1e-6 or math.abs(Time.unscaledDeltaTime - 0.02) > 1e-6 then self.failures = self.failures + 1 end
	if self.frames == 20 then
		if math.abs(Time.time - 0.4) > 1e-4 then self.failures = self.failures + 1 end
		print("first random", self.first)
		Application.Quit(self.failures)
	end
end
return Clock
)");
		project.WriteScriptScene("Main", "Assets/Scripts/Clock.lua");
		const ProcessResult first = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless" });
		INFO(first.StdOut << first.StdErr);
		CHECK(first.ExitCode == 0);
		const ProcessResult second = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless" });
		const size_t firstAt = first.StdOut.find("first random");
		const size_t secondAt = second.StdOut.find("first random");
		REQUIRE(firstAt != std::string::npos);
		REQUIRE(secondAt != std::string::npos);
		CHECK(first.StdOut.substr(firstAt, first.StdOut.find('\n', firstAt) - firstAt) == second.StdOut.substr(secondAt, second.StdOut.find('\n', secondAt) - secondAt));
	}

	TEST_CASE("Runtime: Scene.Load switches after the frame and raises load errors in the script")
	{
		TestGameProject project;
		project.Write("Assets/Scenes/Broken.scene", "FileVersion: 1\nScene: Broken\nEntities: [ { Entity: 5, Transform: { Translation: nope } } ]\n");
		project.Write("Assets/Scripts/Loader.lua", R"(local Loader = {}
function Loader:OnStart()
	Application.targetFrameRate = 1000
	local ok, message = pcall(Scene.Load, "Assets/Scenes/Broken.scene")
	self.reported = not ok and string.find(message, "Broken.scene", 1, true) ~= nil
	Scene.Load("Assets/Scenes/Second.scene")
	self.stillHere = Scene.name == "Main"
end
function Loader:OnDestroy()
	Prefs.SetBool("reported", self.reported)
	Prefs.SetBool("stillHere", self.stillHere)
end
return Loader
)");
		project.Write("Assets/Scripts/Checker.lua", R"(local Checker = {}
function Checker:OnStart()
	local failures = 0
	if Scene.name ~= "Second" then failures = failures + 1 end
	if not Prefs.GetBool("reported", false) then failures = failures + 1 end
	if not Prefs.GetBool("stillHere", false) then failures = failures + 1 end
	if Application.targetFrameRate ~= 1000 then failures = failures + 1 end
	Application.Quit(failures)
end
return Checker
)");
		project.WriteScriptScene("Main", "Assets/Scripts/Loader.lua");
		project.WriteScriptScene("Second", "Assets/Scripts/Checker.lua");
		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless", "--timeout-frames", "100" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
		CHECK(Contains(result, "Scene.Load: switching to 'Assets/Scenes/Second.scene'"));
	}

	TEST_CASE("Runtime: quitting wins over a scene switch requested in the same frame")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/LoadAndQuit.lua", R"(local LoadAndQuit = {}
function LoadAndQuit:OnStart()
	Scene.Load("Assets/Scenes/Other.scene")
	Application.Quit(0)
end
return LoadAndQuit
)");
		// Starting the other scene would replace the exit code.
		project.Write("Assets/Scripts/QuitNine.lua", "local QuitNine = {}\nfunction QuitNine:OnCreate() Application.Quit(9) end\nreturn QuitNine\n");
		project.WriteScriptScene("Main", "Assets/Scripts/LoadAndQuit.lua");
		project.WriteScriptScene("Other", "Assets/Scripts/QuitNine.lua");
		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless", "--timeout-frames", "50" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
		CHECK_FALSE(Contains(result, "switching to"));
	}

	TEST_CASE("Runtime: Application.targetFrameRate caps the frame rate")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Capped.lua", R"(local Capped = {}
function Capped:OnStart() Application.targetFrameRate = 50; self.frames = 0 end
function Capped:OnUpdate(dt)
	self.frames = self.frames + 1
	if self.frames == 11 then
		-- The cap's first frame only starts its clock; from then on it waits at least one period per frame:
		-- nine periods (0.18 s) before the eleventh frame, a little less for float rounding. A lower bound
		-- only (busy machines take longer); 0.19 relied on a slow first frame, which graphics give.
		Application.Quit(Time.unscaledTime >= 0.175 and 0 or 1)
	end
end
return Capped
)");
		project.WriteScriptScene("Main", "Assets/Scripts/Capped.lua");
		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "100" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
	}

	TEST_CASE("Runtime: headless runs are paced by the project's HeadlessFrameRate or --frame-rate")
	{
		// The cap's first frame only starts its clock (see the targetFrameRate test): the eleventh frame
		// comes at least nine periods (0.45 s at 20 fps) after the first, far later than eleven uncapped
		// frames. Lower bounds only.
		constexpr std::string_view PacedScript = R"(local Paced = {}
function Paced:OnStart() self.frames = 0 end
function Paced:OnUpdate(dt)
	self.frames = self.frames + 1
	if self.frames == 11 then Application.Quit(Time.unscaledTime >= 0.44 and 0 or 1) end
end
return Paced
)";
		// The test project file ends inside its Player section.
		SUBCASE("the project's setting")
		{
			TestGameProject project("Paced", "  HeadlessFrameRate: 20\n");
			project.Write("Assets/Scripts/Paced.lua", PacedScript);
			project.WriteScriptScene("Main", "Assets/Scripts/Paced.lua");
			const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "100" });
			INFO(result.StdOut << result.StdErr);
			CHECK(result.ExitCode == 0);
		}
		SUBCASE("--frame-rate overrides an uncapped project")
		{
			TestGameProject project("Uncapped", "  HeadlessFrameRate: 0\n");
			project.Write("Assets/Scripts/Paced.lua", PacedScript);
			project.WriteScriptScene("Main", "Assets/Scripts/Paced.lua");
			const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--no-graphics", "--frames", "100", "--frame-rate", "20" });
			INFO(result.StdOut << result.StdErr);
			CHECK(result.ExitCode == 0);
		}
		SUBCASE("test runs: only --frame-rate paces them")
		{
			// Test runs have a fixed frame time, so the script cannot see the pacing: the process takes at least
			// nine periods of 1/20 s for eleven frames (startup only adds to that).
			TestGameProject project;
			project.Write("Assets/Scripts/Quitter.lua", QuitScript);
			project.WriteScriptScene("Main", "Assets/Scripts/Quitter.lua", "{ frames: 11, code: 0 }");
			const auto start = std::chrono::steady_clock::now();
			const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless", "--frame-rate", "20" });
			const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			INFO(result.StdOut << result.StdErr);
			CHECK(result.ExitCode == 0);
			CHECK(seconds >= 0.44);
		}
	}

	TEST_CASE("Runtime: --no-graphics creates no GPU device, even on a machine with one")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Quitter.lua", QuitScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Quitter.lua", "{ frames: 3, code: 0 }");
		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--no-graphics" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
		// --no-graphics implies --headless and is reported apart from a machine without a GPU ("off").
		CHECK(Contains(result, "graphics: disabled"));
		CHECK(Contains(result, "Runtime started (headless, no graphics)"));
		CHECK_FALSE(Contains(result, "Vulkan"));

		// A project whose headless frame rate is out of range cannot start.
		TestGameProject invalid("Too Fast", "  HeadlessFrameRate: 5000\n");
		const ProcessResult tooFast = RunRuntime({ "--project", invalid.GetDirectoryText(), "--no-graphics", "--frames", "2" });
		CHECK(tooFast.ExitCode == 1);
		CHECK(Contains(tooFast, "Player.HeadlessFrameRate must be 0 (no cap) to 1000"));
	}

	TEST_CASE("Runtime: --help lists the dedicated-server options")
	{
		const ProcessResult result = RunRuntime({ "--help" });
		CHECK(result.ExitCode == 0);
		CHECK(Contains(result, "--no-graphics"));
		CHECK(Contains(result, "--frame-rate <N>"));
		CHECK(Contains(result, "--server"));
		CHECK(Contains(result, "--host"));
		CHECK(Contains(result, "--connect <ADDRESS[:PORT]>"));
		CHECK(Contains(result, "--port <N>"));
		CHECK(Contains(result, "--quit-on-disconnect"));
		CHECK(Contains(result, "Player.HeadlessFrameRate"));
	}

	TEST_CASE("Runtime: a headless server and a headless client play together in two processes")
	{
		// The test project file ends inside its Player section; Network is a section of its own.
		TestGameProject project("Duo", "Network:\n  BindAddress: 127.0.0.1\n");
		project.Write("Assets/Prefabs/Player.prefab", PlayerPrefab);
		project.Write("Assets/Scripts/Duo.lua", DuoScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Duo.lua", "{ player: !asset Assets/Prefabs/Player.prefab }");
		// One run first, so both processes read the same asset IDs instead of each writing .meta files.
		const ProcessResult prepared = RunRuntime({ "--project", project.GetDirectoryText(), "--no-graphics", "--frames", "1" });
		REQUIRE(prepared.ExitCode == 0);

		// A free port both processes agree on (a server on port 0 could not tell the other process).
		const std::string port = std::to_string(ReserveLoopbackPort());
		const std::vector<std::string> common = { "--project", project.GetDirectoryText(), "--test", "--no-graphics", "--frame-rate", "60", "--timeout-frames", "3600" };
		std::vector<std::string> serverArguments = common;
		serverArguments.insert(serverArguments.end(), { "--server", "--port", port });
		std::vector<std::string> clientArguments = common;
		clientArguments.insert(clientArguments.end(), { "--connect", "127.0.0.1:" + port, "--quit-on-disconnect" });

		// Both run at once; doctest's checks stay on this thread.
		const std::filesystem::path runtime = GetRuntimeExecutable();
		Result<ProcessResult> server = Error("not run");
		Result<ProcessResult> client = Error("not run");
		std::thread serverThread([&]() { server = Process::Run(runtime, serverArguments, runtime.parent_path(), std::chrono::seconds(300)); });
		std::thread clientThread([&]() { client = Process::Run(runtime, clientArguments, runtime.parent_path(), std::chrono::seconds(300)); });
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
		CHECK(Contains(*server, "graphics: disabled"));
		CHECK(Contains(*server, "Network: server listening on 127.0.0.1:" + port));
		CHECK(Contains(*server, "Network: client 1 joined"));
		CHECK(Contains(*server, "the client reported\t0\tfailure(s)"));
		CHECK(Contains(*client, "Network: connected as client 1"));
		CHECK(Contains(*client, "The connection to the server ended (ServerShutdown): --quit-on-disconnect ends the run"));
	}

	TEST_CASE("Runtime: a network role that cannot start, or a connection that fails, ends the run with code 1")
	{
		TestGameProject project("Lonely", "Network:\n  BindAddress: 127.0.0.1\n  Timeout: 1\n");
		project.Write("Assets/Scripts/Idle.lua", IdleScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Idle.lua");

		// Another socket holds the port: the server cannot listen, so the run ends at once.
		Scope<NetworkTransport> holder = CreateUdpTransport();
		REQUIRE(holder->Listen("127.0.0.1", 0, 1, TransportLimits()).IsOk());
		const ProcessResult busy = RunRuntime({ "--project", project.GetDirectoryText(), "--no-graphics", "--frame-rate", "0", "--frames", "100000", "--server", "--port", std::to_string(holder->GetPort()) });
		INFO("Server: " << busy.StdOut << busy.StdErr);
		CHECK(busy.ExitCode == 1);
		CHECK(Contains(busy, "The network could not start"));
		holder->Close();

		// Nobody answers: the connection fails after Network.Timeout (1 s), long before the frames run out.
		const std::string port = std::to_string(ReserveLoopbackPort());
		const ProcessResult unanswered = RunRuntime({ "--project", project.GetDirectoryText(), "--no-graphics", "--frame-rate", "60", "--frames", "3600", "--connect", "127.0.0.1:" + port, "--quit-on-disconnect" });
		INFO("Client: " << unanswered.StdOut << unanswered.StdErr);
		CHECK(unanswered.ExitCode == 1);
		CHECK(Contains(unanswered, "The connection to the server ended (ConnectFailed): --quit-on-disconnect ends the run"));
	}

	TEST_CASE("Runtime: --api-coverage counts the Lua API no script used")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Quitter.lua", QuitScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Quitter.lua", "{ frames: 2, code: 0 }");
		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless", "--api-coverage" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 255); // hundreds of unused members, capped
		CHECK(Contains(result, "Lua API members were not used by any script"));
		CHECK(Contains(result, "Physics.Raycast"));
		CHECK_FALSE(Contains(result, "\n  Application.Quit\n"));
	}

	TEST_CASE("Runtime: a game that cannot start fails with exit code 1")
	{
		// No exported game next to the executable, and nothing else to run.
		const ProcessResult noGame = RunRuntime({ "--headless", "--frames", "2" });
		CHECK(noGame.ExitCode == 1);
		CHECK(Contains(noGame, "there is no game to run"));

		TestGameProject project;
		const ProcessResult missingScene = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "2" });
		INFO(missingScene.StdOut << missingScene.StdErr);
		CHECK(missingScene.ExitCode == 1);
		CHECK(Contains(missingScene, "The start scene 'Assets/Scenes/Main.scene' was not found"));

		const ProcessResult missingProject = RunRuntime({ "--project", project.GetDirectoryText() + "/Nowhere", "--headless", "--frames", "2" });
		CHECK(missingProject.ExitCode == 1);
		CHECK(Contains(missingProject, "cannot open the project"));
	}

	TEST_CASE("Runtime: invalid command lines exit with code 2")
	{
		TestGameProject project;
		const std::vector<std::vector<std::string>> invalid = {
			{ "--project", project.GetDirectoryText(), "--test", "--frames", "5" },
			{ "--project", project.GetDirectoryText(), "--timeout-frames", "5" },
			{ "--project", project.GetDirectoryText(), "--test", "--timeout-frames", "0" },
			{ "--demo-scene", "--project", project.GetDirectoryText() },
			{ "--unknown-flag" },
			{ "--demo-scene", "--physics-threads", "many" },
			{ "--demo-scene", "--physics-threads", "-1" },
			{ "--demo-scene", "--physics-threads", "65" },
			{ "--demo-scene", "--verify-report", "report.json" },
			{ "--project", project.GetDirectoryText(), "--verify-report=" },
			{ "--demo-scene", "--log-file=" },
			{ "--project", project.GetDirectoryText(), "--frame-rate", "-1" },
			{ "--project", project.GetDirectoryText(), "--frame-rate", "1001" },
			{ "--project", project.GetDirectoryText(), "--frame-rate", "fast" },
			{ "--project", project.GetDirectoryText(), "--frame-rate=" },
			{ "--demo-scene", "--no-graphics" },
			{ "--project", project.GetDirectoryText(), "--no-graphics", "--vk-validation" },
			{ "--project", project.GetDirectoryText(), "--server", "--host" },
			{ "--project", project.GetDirectoryText(), "--host", "--connect", "127.0.0.1" },
			{ "--project", project.GetDirectoryText(), "--port", "7777" },
			{ "--project", project.GetDirectoryText(), "--server", "--port", "70000" },
			{ "--project", project.GetDirectoryText(), "--server", "--port", "many" },
			{ "--project", project.GetDirectoryText(), "--connect", "127.0.0.1:0" },
			{ "--project", project.GetDirectoryText(), "--connect", ":7777" },
			{ "--project", project.GetDirectoryText(), "--connect", "127.0.0.1:7777", "--port", "7778" },
			{ "--project", project.GetDirectoryText(), "--connect", "127.0.0.1", "--port", "0" },
			{ "--project", project.GetDirectoryText(), "--quit-on-disconnect" },
			{ "--project", project.GetDirectoryText(), "--server", "--quit-on-disconnect" },
			{ "--demo-scene", "--server" },
			{ "--project", project.GetDirectoryText(), "--lua-debug-wait" },
			{ "--project", project.GetDirectoryText(), "--lua-debug-port", "-1" },
			{ "--project", project.GetDirectoryText(), "--lua-debug-port", "70000" },
		};
		for (const std::vector<std::string>& arguments : invalid)
		{
			const ProcessResult result = RunRuntime(arguments);
			INFO(arguments.front() << " ...: " << result.StdOut << result.StdErr);
			CHECK(result.ExitCode == 2);
		}
	}

	TEST_CASE("Runtime: --no-plugins runs a project without its C# plugins")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Quitter.lua", QuitScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Quitter.lua", "{ frames: 2, code: 0 }");
		// A plugin that could never build: with --no-plugins it is not even looked at.
		project.Write("Plugins/Broken/Broken.csproj", "this is not a project file\n");
		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless", "--no-plugins" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
		CHECK(Contains(result, "plugins: false"));
		CHECK_FALSE(Contains(result, "Broken"));
	}

	TEST_CASE("Runtime: --physics-threads sets the Jolt worker count")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Quitter.lua", QuitScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Quitter.lua", "{ frames: 3, code: 0 }");
		for (const std::string threads : { "0", "3" })
		{
			const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--test", "--headless", "--physics-threads", threads });
			INFO(result.StdOut << result.StdErr);
			CHECK(result.ExitCode == 0);
			CHECK(Contains(result, fmt::format(", {} worker threads)", threads)));
		}
	}

	TEST_CASE("Runtime: the demo scene runs without a game")
	{
		const ProcessResult result = RunRuntime({ "--demo-scene", "--headless", "--frames", "3" });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
		CHECK(Contains(result, "shut down after 3 frame(s)"));
	}

	TEST_CASE("Runtime: --version prints the build identity as one JSON line")
	{
		const ProcessResult result = RunRuntime({ "--version" });
		CHECK(result.ExitCode == 0);
		// Nothing else on stdout (no log lines): one line, "\r\n"-terminated on Windows.
		std::string output = result.StdOut;
		while (!output.empty() && (output.back() == '\n' || output.back() == '\r'))
			output.pop_back();
		CHECK(output == FormatVersionLine("Melaphyre-Runtime"));
		Result<ReportedBuild> build = ParseVersionOutput(result.StdOut);
		REQUIRE(build.IsOk());
		CHECK(build->Identity == GetBuildInfo().Identity);
		CHECK(build->Configuration == GetBuildInfo().Configuration);
	}

	TEST_CASE("Runtime: --verify-report writes what the run proved")
	{
		TestGameProject project("Proof");
		project.Write("Assets/Scripts/Idle.lua", IdleScript);
		project.Write("Assets/Scripts/Faulty.lua", FaultScript);
		project.Write("Assets/Scripts/Quitter.lua", QuitScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Idle.lua");
		project.WriteScriptScene("Faulty", "Assets/Scripts/Faulty.lua");
		project.WriteScriptScene("Quits", "Assets/Scripts/Quitter.lua", "{ frames: 4, code: 0 }");
		TemporaryDirectory output("MelaphyreReport");
		auto readReport = [](const std::filesystem::path& file) {
			Result<std::string> text = FileSystem::ReadText(file);
			REQUIRE_MESSAGE(text.IsOk(), (text.IsOk() ? std::string() : text.GetError()));
			Result<VerificationReport> report = ParseVerificationReport(*text);
			REQUIRE_MESSAGE(report.IsOk(), (report.IsOk() ? std::string() : report.GetError()));
			return std::move(report).GetValue();
		};

		const ProcessResult clean = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "6", "--verify-report", FileSystem::ToUTF8(output / "clean.json") });
		INFO(clean.StdOut << clean.StdErr);
		CHECK(clean.ExitCode == 0);
		const VerificationReport report = readReport(output / "clean.json");
		CHECK(report.Build.Identity == GetBuildInfo().Identity);
		CHECK(report.Game == "Proof");
		CHECK(report.StartScene == "Assets/Scenes/Main.scene");
		CHECK(report.StartSceneLoaded);
		CHECK(report.StartSceneName == "Main");
		CHECK(report.Frames == 6);
		CHECK(report.RequestedFrames == 6);
		CHECK(report.ScriptFaults == 0);
		CHECK(report.EngineErrors == 0);
		CHECK(report.RuntimeFailures == 0);
		CHECK_FALSE(report.QuitRequested);
		CHECK(report.ExitCode == 0);

		const ProcessResult faulty = RunRuntime({ "--project", project.GetDirectoryText(), "--scene", "Assets/Scenes/Faulty.scene", "--headless", "--frames", "4", "--verify-report", FileSystem::ToUTF8(output / "faulty.json") });
		CHECK(faulty.ExitCode == 1);
		const VerificationReport faults = readReport(output / "faulty.json");
		CHECK(faults.StartScene == "Assets/Scenes/Faulty.scene");
		CHECK(faults.ScriptFaults == 1);
		CHECK(faults.EngineErrors == 1);
		CHECK(faults.ExitCode == 1);

		const ProcessResult quits = RunRuntime({ "--project", project.GetDirectoryText(), "--scene", "Assets/Scenes/Quits.scene", "--headless", "--frames", "60", "--verify-report", FileSystem::ToUTF8(output / "quits.json") });
		CHECK(quits.ExitCode == 0);
		const VerificationReport quit = readReport(output / "quits.json");
		CHECK(quit.QuitRequested);
		CHECK(quit.Frames == 4);
		CHECK(quit.RequestedFrames == 60);

		// A start scene that does not exist: the report says so, and the run fails.
		const ProcessResult missing = RunRuntime({ "--project", project.GetDirectoryText(), "--scene", "Assets/Scenes/Nowhere.scene", "--headless", "--frames", "4", "--verify-report", FileSystem::ToUTF8(output / "missing.json") });
		CHECK(missing.ExitCode == 1);
		const VerificationReport notLoaded = readReport(output / "missing.json");
		CHECK_FALSE(notLoaded.StartSceneLoaded);
		CHECK(notLoaded.StartSceneName.empty());
		CHECK(notLoaded.Frames == 0);
		CHECK(notLoaded.RuntimeFailures == 1);

		// A report that cannot be written fails the run (the folder is a file).
		REQUIRE(FileSystem::WriteText(output / "file", "x").IsOk());
		const ProcessResult unwritable = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "2", "--verify-report", FileSystem::ToUTF8(output / "file" / "report.json") });
		CHECK(unwritable.ExitCode == 1);
		CHECK(Contains(unwritable, "The verification report could not be written"));
	}

	TEST_CASE("Runtime: --log-file writes the whole log to the given file")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Idle.lua", IdleScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Idle.lua");
		TemporaryDirectory output("MelaphyreLog");
		const std::filesystem::path log = output / "Logs" / "game.log";
		REQUIRE(FileSystem::CreateDirectories(log.parent_path()).IsOk());
		REQUIRE(FileSystem::WriteText(log, "an older run\n").IsOk());

		const ProcessResult result = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "3", "--log-file", FileSystem::ToUTF8(log) });
		INFO(result.StdOut << result.StdErr);
		CHECK(result.ExitCode == 0);
		const std::string text = FileSystem::ReadText(log).ValueOr(std::string());
		// From the first message to the last, in the file format with levels; emptied first.
		CHECK(text.find("an older run") == std::string::npos);
		CHECK(text.find(fmt::format("[info] [Core] Melaphyre {}", GetBuildInfo().Identity)) != std::string::npos);
		CHECK(text.find("Starting scene 'Main'") != std::string::npos);
		CHECK(text.find("shut down after 3 frame(s)") != std::string::npos);

		// A file that cannot be written is a bad command line.
		const ProcessResult unwritable = RunRuntime({ "--project", project.GetDirectoryText(), "--headless", "--frames", "3", "--log-file", FileSystem::ToUTF8(output.GetPath()) });
		CHECK(unwritable.ExitCode == 2);
		CHECK(Contains(unwritable, "cannot be written"));
	}

	TEST_CASE("Runtime: a debugger client attaches with --lua-debug-port, stops the game at a breakpoint and ends it")
	{
		constexpr std::string_view CounterScript = "local Counter = {}\nfunction Counter:OnUpdate(dt)\n\tself.count = (self.count or 0) + 1\n\tprint('counted', self.count)\nend\nreturn Counter\n";
		TestGameProject project("Debugged");
		project.Write("Assets/Scripts/Counter.lua", CounterScript);
		project.WriteScriptScene("Main", "Assets/Scripts/Counter.lua");
		const ProcessResult prepared = RunRuntime({ "--project", project.GetDirectoryText(), "--no-graphics", "--frames", "1" });
		REQUIRE(prepared.ExitCode == 0);

		// --lua-debug-port 0: the game listens on a free TCP port and names it in its log's attach line. No
		// port is reserved beforehand: one free for UDP, or free a moment ago, may be one the game cannot
		// bind (Windows excludes TCP port ranges). --lua-debug-wait: the game waits for the client's
		// configuration, so the breakpoint stops the first update.
		TemporaryDirectory logs("MelaphyreDebugLog");
		const std::filesystem::path logFile = logs / "player.log";
		const std::filesystem::path runtime = GetRuntimeExecutable();
		const std::vector<std::string> arguments = { "--project", project.GetDirectoryText(), "--no-graphics", "--frame-rate", "60", "--frames", "36000", "--lua-debug-port", "0", "--lua-debug-wait", "--log-file", FileSystem::ToUTF8(logFile) };
		Result<ProcessResult> game = Error("not run");
		std::atomic<bool> exited = false;
		// Bounded: a game nobody attaches to waits under --lua-debug-wait until this timeout ends it.
		std::thread gameThread([&]() {
			game = Process::Run(runtime, arguments, runtime.parent_path(), std::chrono::seconds(120));
			exited = true;
		});
		std::optional<TcpStream> client;
		// However the test leaves (a failed REQUIRE throws), the game's thread is joined, and a connected
		// client first tells the game to end.
		struct GameGuard
		{
			std::thread& Thread;
			std::optional<TcpStream>& Client;
			~GameGuard()
			{
				if (!Thread.joinable())
					return;
				if (Client)
				{
					const nlohmann::json message = { { "seq", 1000 }, { "type", "request" }, { "command", "disconnect" }, { "arguments", { { "terminateDebuggee", true } } } };
					static_cast<void>(Client->Send(DebugAdapterFraming::Frame(message.dump()), std::chrono::seconds(5)));
				}
				Thread.join();
			}
		} guard{ gameThread, client };

		// The game starts in its own time: read its port from the log (flushed at least every second), then
		// connect, for at most a minute in all. Attempts are paced by the clock, not counted: a refused
		// loopback connection fails at once on POSIX.
		constexpr std::string_view AttachLine = "attach a Debug Adapter Protocol client (VS Code) to 127.0.0.1:";
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
		std::optional<uint16_t> port;
		while (!client && !exited && std::chrono::steady_clock::now() < deadline)
		{
			if (!port)
			{
				const std::string log = FileSystem::ReadText(logFile).ValueOr(std::string());
				if (const size_t at = log.find(AttachLine); at != std::string::npos)
				{
					const char* digits = log.data() + at + AttachLine.size();
					uint16_t value = 0;
					if (const auto [end, error] = std::from_chars(digits, log.data() + log.size(), value); error == std::errc() && value != 0)
						port = value;
				}
			}
			if (port)
			{
				if (Result<TcpStream> connected = TcpStream::Connect(*port, std::chrono::milliseconds(500)); connected)
				{
					client = std::move(*connected);
					break;
				}
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		if (!client)
		{
			gameThread.join();
			const std::string log = FileSystem::ReadText(logFile).ValueOr(std::string());
			FAIL("the game never listened for a debugger: " << (game ? game->StdOut + game->StdErr : game.GetError()) << "\nlog:\n"
															<< log);
		}
		DebugAdapterFraming framing;
		std::vector<nlohmann::json> received;
		int sequence = 1;
		auto send = [&](const std::string& command, nlohmann::json arguments) {
			const nlohmann::json message = { { "seq", sequence++ }, { "type", "request" }, { "command", command }, { "arguments", std::move(arguments) } };
			REQUIRE(client->Send(DebugAdapterFraming::Frame(message.dump()), std::chrono::seconds(5)).IsOk());
		};
		// Receives until a message satisfies `wanted` (bounded: about a minute).
		auto receiveUntil = [&](const std::function<bool(const nlohmann::json&)>& wanted) -> std::optional<nlohmann::json> {
			for (int round = 0; round < 600; round++)
			{
				for (Result<std::optional<std::string>> message = framing.Next(); message.IsOk() && *message; message = framing.Next())
					received.push_back(nlohmann::json::parse(**message));
				for (const nlohmann::json& message : received)
				{
					if (wanted(message))
						return message;
				}
				Result<std::optional<std::string>> bytes = client->Receive(std::chrono::milliseconds(100));
				if (bytes.IsError())
					return std::nullopt;
				if (*bytes)
					framing.Append(**bytes);
			}
			return std::nullopt;
		};
		auto response = [&](const std::string& command) {
			return receiveUntil([&](const nlohmann::json& message) { return message["type"] == "response" && message["command"] == command; });
		};

		send("initialize", { { "adapterID", "test" } });
		REQUIRE(response("initialize"));
		send("attach", nlohmann::json::object());
		REQUIRE(response("attach"));
		const std::string file = FileSystem::ToUTF8(project.GetDirectory() / "Assets" / "Scripts" / "Counter.lua");
		send("setBreakpoints", { { "source", { { "path", file } } }, { "breakpoints", nlohmann::json::array({ { { "line", 4 } } }) } });
		std::optional<nlohmann::json> breakpoints = response("setBreakpoints");
		REQUIRE(breakpoints);
		CHECK((*breakpoints)["body"]["breakpoints"][0]["verified"] == true);
		send("configurationDone", nlohmann::json::object());
		REQUIRE(response("configurationDone"));

		std::optional<nlohmann::json> stopped = receiveUntil([](const nlohmann::json& message) { return message["type"] == "event" && message["event"] == "stopped"; });
		REQUIRE(stopped);
		CHECK((*stopped)["body"]["reason"] == "breakpoint");
		send("stackTrace", { { "threadId", 1 } });
		std::optional<nlohmann::json> trace = response("stackTrace");
		REQUIRE(trace);
		CHECK((*trace)["body"]["stackFrames"][0]["line"] == 4);
		send("evaluate", { { "expression", "self.count" }, { "frameId", (*trace)["body"]["stackFrames"][0]["id"] } });
		std::optional<nlohmann::json> evaluated = response("evaluate");
		REQUIRE(evaluated);
		CHECK((*evaluated)["body"]["result"] == "1");

		// Ending the debuggee while it is stopped: the stopped script ends there and the game quits.
		send("disconnect", { { "terminateDebuggee", true } });
		REQUIRE(response("disconnect"));
		gameThread.join();
		REQUIRE_MESSAGE(game.IsOk(), (game.IsOk() ? std::string() : game.GetError()));
		INFO(game->StdOut << game->StdErr);
		CHECK_FALSE(game->TimedOut);
		CHECK(game->ExitCode == 0);
		CHECK(Contains(*game, "Lua debugger: Breakpoint at Assets/Scripts/Counter.lua:4"));
		CHECK_FALSE(Contains(*game, "counted"));
	}
}
