#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Remote/SessionFile.h"

#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Engine/VerificationReport.h"

#include <thread>

// End to end with real processes: a headless editor started with --serve, driven by the `melaphyre`
// CLI (commands, batch files, MCP over stdio), --exec batch runs, and the project lock.

using namespace Melaphyre;

namespace {

	constexpr std::chrono::seconds StartupTimeout{ 120 };
	constexpr std::chrono::seconds RunTimeout{ 120 };

	// A headless editor serving a new project; it exits with this test process (--parent-pid).
	class HeadlessEditor
	{
	public:
		explicit HeadlessEditor(const std::filesystem::path& project)
			: m_Project(project)
		{
			const std::vector<std::string> arguments = { "--new-project", project.generic_string(), "--template", "Empty", "--headless", "--serve", "--no-gpu", "--parent-pid",
				std::to_string(Process::GetCurrentProcessID()), "--idle-timeout", "300" };
			ProcessSpawnOptions options;
			options.OutputFile = project.parent_path() / "editor.log";
			Result<ProcessID> pid = Process::Spawn(Tests::GetEditorExecutable(), arguments, options);
			REQUIRE_MESSAGE(pid.IsOk(), (pid.IsOk() ? std::string() : pid.GetError()));
			m_Pid = *pid;

			const auto deadline = std::chrono::steady_clock::now() + StartupTimeout;
			while (std::chrono::steady_clock::now() < deadline)
			{
				Result<EditorSession> session = SessionFile::Read(SessionFile::GetPath(project));
				if (session.IsOk() && session->Pid == m_Pid)
				{
					m_Session = *session;
					return;
				}
				REQUIRE_MESSAGE(Process::IsProcessAlive(m_Pid), "the editor exited during startup; see ", options.OutputFile.string());
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
			}
			FAIL("the editor did not write its session file in time");
		}

		~HeadlessEditor()
		{
			if (Process::IsProcessAlive(m_Pid))
				static_cast<void>(Process::Run(Tests::GetCliExecutable(), { "stop", "--force", "--project", m_Project.generic_string(), "--no-start" }, {}, RunTimeout));
		}

		bool WaitForExit(std::chrono::seconds timeout) const
		{
			const auto deadline = std::chrono::steady_clock::now() + timeout;
			while (Process::IsProcessAlive(m_Pid) && std::chrono::steady_clock::now() < deadline)
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
			return !Process::IsProcessAlive(m_Pid);
		}

		ProcessID GetPid() const { return m_Pid; }
		const EditorSession& GetSession() const { return m_Session; }
	private:
		std::filesystem::path m_Project;
		ProcessID m_Pid = 0;
		EditorSession m_Session;
	};

	ProcessResult RunCli(const std::vector<std::string>& arguments, std::string input = {})
	{
		ProcessRunOptions options;
		options.Timeout = RunTimeout;
		options.StandardInput = std::move(input);
		Result<ProcessResult> result = Process::Run(Tests::GetCliExecutable(), arguments, options);
		REQUIRE_MESSAGE(result.IsOk(), (result.IsOk() ? std::string() : result.GetError()));
		CHECK_FALSE(result->TimedOut);
		return *result;
	}

	ProcessResult RunCliIn(const std::filesystem::path& workingDirectory, const std::vector<std::string>& arguments)
	{
		ProcessRunOptions options;
		options.Timeout = RunTimeout;
		options.WorkingDirectory = workingDirectory;
		Result<ProcessResult> result = Process::Run(Tests::GetCliExecutable(), arguments, options);
		REQUIRE_MESSAGE(result.IsOk(), (result.IsOk() ? std::string() : result.GetError()));
		CHECK_FALSE(result->TimedOut);
		return *result;
	}

	// Stops the editor a CLI call started for a project, whatever the test's outcome.
	class StopEditorOnExit
	{
	public:
		explicit StopEditorOnExit(std::filesystem::path project)
			: m_Project(std::move(project))
		{
		}
		~StopEditorOnExit()
		{
			static_cast<void>(Process::Run(Tests::GetCliExecutable(), { "stop", "--force", "--project", m_Project.generic_string(), "--no-start" }, {}, RunTimeout));
		}

		StopEditorOnExit(const StopEditorOnExit&) = delete;
		StopEditorOnExit& operator=(const StopEditorOnExit&) = delete;
	private:
		std::filesystem::path m_Project;
	};

	std::vector<std::string> WithProject(std::vector<std::string> arguments, const std::filesystem::path& project)
	{
		arguments.insert(arguments.end(), { "--project", project.generic_string(), "--no-start" });
		return arguments;
	}

	Json ParseOutput(const ProcessResult& result)
	{
		Result<Json> json = JsonUtils::Parse(result.StdOut);
		REQUIRE_MESSAGE(json.IsOk(), "stdout: ", result.StdOut, "\nstderr: ", result.StdErr);
		return *json;
	}

	std::vector<Json> ParseLines(const std::string& text)
	{
		std::vector<Json> lines;
		size_t start = 0;
		while (start < text.size())
		{
			const size_t end = std::min(text.find('\n', start), text.size());
			if (end > start)
			{
				Result<Json> json = JsonUtils::Parse(std::string_view(text).substr(start, end - start));
				REQUIRE_MESSAGE(json.IsOk(), "not JSON: ", text.substr(start, end - start));
				lines.push_back(*json);
			}
			start = end + 1;
		}
		return lines;
	}

}

TEST_SUITE("Remote")
{
	TEST_CASE("Remote: a headless editor serves the CLI and MCP, then quits on request")
	{
		Tests::TemporaryDirectory directory("MelaphyreHeadless");
		const std::filesystem::path project = directory / "Game";
		HeadlessEditor editor(project);

		ProcessResult result = RunCli(WithProject({ "call", "editor.info", "--json" }, project));
		CHECK(result.ExitCode == 0);
		Json info = ParseOutput(result);
		CHECK(info["mode"] == "headless");
		CHECK(info["pid"] == editor.GetPid());
		CHECK(info["project"]["name"] == "Game");

		result = RunCli(WithProject({ "call", "entity.create", "name=Hero", "preset=Cube", "position=[0,2,0]", "--json" }, project));
		CHECK(result.ExitCode == 0);
		CHECK(ParseOutput(result)["name"] == "Hero");
		result = RunCli(WithProject({ "call", "component.set", R"({"entities":["Hero"],"component":"Transform","values":{"Scale":[2,2,2]}})" }, project));
		CHECK(result.ExitCode == 0);

		// Errors: the editor's (exit 1, with the hint on stderr), usage (2).
		result = RunCli(WithProject({ "call", "entity.get", "entity=Hreo" }, project));
		CHECK(result.ExitCode == 1);
		CHECK(result.StdErr.find("EntityNotFound") != std::string::npos);
		CHECK(result.StdErr.find("Did you mean 'Hero'") != std::string::npos);
		result = RunCli(WithProject({ "call", "entity.get", "entity=Hreo", "--json" }, project));
		CHECK(ParseOutput(result)["error"]["code"] == 1101);
		CHECK(RunCli(WithProject({ "call", "no.command" }, project)).ExitCode == 1);
		CHECK(RunCli(WithProject({ "call", "entity.create", "{broken" }, project)).ExitCode == 2);
		CHECK(RunCli({ "frobnicate" }).ExitCode == 2);
		CHECK(RunCli(WithProject({ "call", "view.screenshot" }, project)).ExitCode == 1); // no renderer yet

		// Parameters on stdin.
		result = RunCli(WithProject({ "call", "entity.find", "-", "--json" }, project), R"({"name":"Her*"})");
		CHECK(ParseOutput(result)["total"] == 1);

		// Batch files.
		const std::filesystem::path batch = directory / "batch.json";
		REQUIRE(FileSystem::WriteText(batch, R"({"fileVersion":1,"steps":[{"id":"e","method":"entity.create","params":{"name":"Enemy"}},{"method":"entity.setParent","params":{"entities":["${e.id}"],"parent":"Hero"}},{"method":"scene.save"}]})").IsOk());
		result = RunCli(WithProject({ "batch", batch.generic_string(), "--json" }, project));
		CHECK(result.ExitCode == 0);
		CHECK(ParseOutput(result)["succeeded"] == 3);
		REQUIRE(FileSystem::WriteText(batch, R"({"fileVersion":1,"steps":[{"method":"entity.rename","params":{"entity":"Nobody","name":"x"}}]})").IsOk());
		CHECK(RunCli(WithProject({ "batch", batch.generic_string() }, project)).ExitCode == 1);

		CHECK(ParseOutput(RunCli(WithProject({ "status", "--json" }, project)))["pid"] == editor.GetPid());
		CHECK(RunCli(WithProject({ "log", "--level", "info", "--limit", "5" }, project)).ExitCode == 0);
		result = RunCli({ "commands", "entity" });
		CHECK(result.ExitCode == 0);
		CHECK(result.StdOut.find("entity.create") != std::string::npos);
		CHECK(ParseOutput(RunCli({ "describe", "entity_create", "--json" }))["name"] == "entity.create");
		CHECK(RunCli({ "describe", "entity.creat" }).ExitCode == 2);
		CHECK(RunCli({ "version" }).StdOut.starts_with("melaphyre "));

		// MCP over stdio against the running editor: the legacy handshake, tools, a call, and the
		// stateless discovery; the server exits when stdin ends.
		const std::string requests = std::string(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"test","version":"1"}}})") + "\n" +
			R"({"jsonrpc":"2.0","method":"notifications/initialized"})" + "\n" +
			R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})" + "\n" +
			R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"entity_find","arguments":{"name":"Enemy"}}})" + "\n" +
			R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"entity_get","arguments":{"entity":"Nobody"}}})" + "\n" +
			R"({"jsonrpc":"2.0","id":5,"method":"server/discover","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}}}})" + "\n";
		result = RunCli({ "mcp", "--project", project.generic_string() }, requests);
		CHECK(result.ExitCode == 0);
		const std::vector<Json> replies = ParseLines(result.StdOut);
		REQUIRE(replies.size() == 5);
		CHECK(replies[0]["result"]["protocolVersion"] == "2025-11-25");
		CHECK(replies[1]["result"]["tools"].size() > 90);
		CHECK(replies[2]["result"]["isError"] == false);
		CHECK(replies[2]["result"]["structuredContent"]["entities"][0]["path"] == "/Hero/Enemy");
		CHECK(replies[3]["result"]["isError"] == true);
		CHECK(replies[4]["result"]["resultType"] == "complete");
		CHECK(Process::IsProcessAlive(editor.GetPid())); // the MCP server did not start this editor, so it leaves it running

		// stop: unsaved changes refuse a plain quit; --force quits (with a recovery file).
		RunCli(WithProject({ "call", "entity.create", "name=Unsaved" }, project));
		result = RunCli(WithProject({ "stop" }, project));
		CHECK(result.ExitCode == 1);
		CHECK(result.StdErr.find("UnsavedChanges") != std::string::npos);
		result = RunCli(WithProject({ "stop", "--force" }, project));
		CHECK(result.ExitCode == 0);
		CHECK(editor.WaitForExit(std::chrono::seconds(30)));
		CHECK_FALSE(FileSystem::Exists(SessionFile::GetPath(project)));
		CHECK(FileSystem::IsDirectory(project / "Library" / "Recovery"));
		CHECK(RunCli(WithProject({ "status" }, project)).ExitCode == 3);
	}

	TEST_CASE("Remote: a headless editor stopped in the Lua debugger answers requests and quits while stopped")
	{
		Tests::TemporaryDirectory directory("MelaphyreHeadlessDebug");
		const std::filesystem::path project = directory / "Game";
		HeadlessEditor editor(project);

		const std::string script = "local Ticker = {}\nfunction Ticker:OnUpdate(dt)\n\tself.ticks = (self.ticks or 0) + 1\nend\nreturn Ticker\n";
		CHECK(RunCli(WithProject({ "call", "asset.write", Json{ { "path", "Assets/Scripts/Ticker.lua" }, { "content", script } }.dump() }, project)).ExitCode == 0);
		CHECK(RunCli(WithProject({ "call", "entity.create", "name=Ticker" }, project)).ExitCode == 0);
		CHECK(RunCli(WithProject({ "call", "lua.attach", R"({"entities":["Ticker"],"script":"Assets/Scripts/Ticker.lua"})" }, project)).ExitCode == 0);
		CHECK(RunCli(WithProject({ "call", "debug.setBreakpoints", R"({"script":"Assets/Scripts/Ticker.lua","breakpoints":[{"line":3}]})" }, project)).ExitCode == 0);
		CHECK(RunCli(WithProject({ "call", "play.start", R"({"paused":true})" }, project)).ExitCode == 0);

		// The wait is answered at the stop while the editor's stop loop keeps serving requests.
		const Json stopped = ParseOutput(RunCli(WithProject({ "call", "debug.continue", R"({"wait":{"frames":30}})", "--json" }, project)));
		CHECK(stopped["stopped"] == true);
		CHECK(stopped["stop"]["line"] == 3);
		CHECK(ParseOutput(RunCli(WithProject({ "call", "debug.evaluate", R"({"expression":"self.ticks == nil"})", "--json" }, project)))["value"] == "true");
		ProcessResult refused = RunCli(WithProject({ "call", "entity.create", "name=Late" }, project));
		CHECK(refused.ExitCode == 1);
		CHECK(refused.StdErr.find("DebuggerStopped") != std::string::npos);

		// Quitting while stopped ends the stopped scripts, unwinds the frame and exits.
		CHECK(RunCli(WithProject({ "stop", "--force" }, project)).ExitCode == 0);
		CHECK(editor.WaitForExit(std::chrono::seconds(30)));
		CHECK_FALSE(FileSystem::Exists(SessionFile::GetPath(project)));
	}

	TEST_CASE("Remote: the CLI creates and opens projects without --project")
	{
		Tests::TemporaryDirectory directory("MelaphyreCliProjects");
		// No project around the working directory, and none named by the environment.
		Tests::ScopedEnvironmentVariable noProject("MELAPHYRE_PROJECT", "");
		const std::filesystem::path project = directory / "Fresh";

		// The editors these calls start keep serving their project (here they end with the CLI process:
		// Process::Run ends what its child started; the guards stop any that remain).
		{
			StopEditorOnExit stop(project);
			// call project.create starts an editor that creates the project and serves it.
			ProcessResult created = RunCliIn(directory.GetPath(), { "call", "project.create", "path=Fresh", "template=Empty", "--json" });
			INFO(created.StdOut << created.StdErr);
			REQUIRE(created.ExitCode == 0);
			const Json info = ParseOutput(created);
			CHECK(info["name"] == "Fresh");
			CHECK(info["openScene"]["entityCount"] == 0);
			CHECK(FileSystem::Exists(project / "Fresh.mproj"));
			CHECK(created.StdErr.find("Created the project and started a headless editor") != std::string::npos);

			// Creating it again is refused like the command refuses it; project.open serves the project.
			ProcessResult again = RunCliIn(directory.GetPath(), { "call", "project.create", "path=Fresh" });
			CHECK(again.ExitCode == 1);
			CHECK(again.StdErr.find("AlreadyExists") != std::string::npos);
			CHECK(ParseOutput(RunCliIn(directory.GetPath(), { "call", "project.open", "path=Fresh", "--json" }))["name"] == "Fresh");
		}

		{
			// `new` with a name and the default template.
			const std::filesystem::path second = directory / "Second";
			StopEditorOnExit stop(second);
			ProcessResult made = RunCliIn(directory.GetPath(), { "new", "Second", "--name", "Space Game", "--json" });
			INFO(made.StdOut << made.StdErr);
			REQUIRE(made.ExitCode == 0);
			const Json info = ParseOutput(made);
			CHECK(info["name"] == "Space Game");
			CHECK(info["openScene"]["entityCount"].get<int64_t>() > 0); // the 3D starter scene
		}

		// Parameters are checked against the command's schema before any editor starts.
		CHECK(RunCliIn(directory.GetPath(), { "call", "project.create", "path=Third", "template=Nope" }).StdErr.find("InvalidParams") != std::string::npos);
		CHECK(RunCliIn(directory.GetPath(), { "call", "project.create" }).ExitCode == 1);
		CHECK(RunCliIn(directory.GetPath(), { "call", "project.create", "path=Third", "name=a/b" }).StdErr.find("is not a valid project name") != std::string::npos);
		CHECK_FALSE(FileSystem::Exists(directory / "Third"));
		CHECK(RunCliIn(directory.GetPath(), { "new" }).ExitCode == 2);
		ProcessResult missing = RunCliIn(directory.GetPath(), { "call", "project.open", "path=Nowhere" });
		CHECK(missing.ExitCode == 1);
		CHECK(missing.StdErr.find("is not a Melaphyre project") != std::string::npos);
		CHECK(missing.StdErr.find("melaphyre new") != std::string::npos);

		// Other commands still need a project, and say how to make one.
		ProcessResult none = RunCliIn(directory.GetPath(), { "call", "editor.info" });
		CHECK(none.ExitCode == 2);
		CHECK(none.StdErr.find("melaphyre new") != std::string::npos);

		// The help says what the commands do: status never starts an editor (exit 3 without one).
		const std::string help = RunCli({ "help" }).StdOut;
		CHECK(help.find("new <dir>") != std::string::npos);
		CHECK(help.find("status and stop never start one") != std::string::npos);
		CHECK(RunCli({ "status", "--project", project.generic_string() }).ExitCode == 3);
	}

	TEST_CASE("Remote: --exec runs a batch file and exits with its outcome; the project lock holds")
	{
		Tests::TemporaryDirectory directory("MelaphyreExec");
		const std::filesystem::path project = directory / "Game";
		const std::filesystem::path batch = directory / "setup.json";
		const std::filesystem::path output = directory / "result.json";
		REQUIRE(FileSystem::WriteText(batch, R"({"fileVersion":1,"atomic":false,"steps":[{"method":"entity.create","params":{"name":"Floor","preset":"Plane"}},{"method":"scene.save"}]})").IsOk());

		const std::vector<std::string> run = { "--new-project", project.generic_string(), "--template", "Empty", "--headless", "--no-gpu", "--exec", batch.generic_string(), "--exec-output", output.generic_string() };
		Result<ProcessResult> result = Process::Run(Tests::GetEditorExecutable(), run, {}, RunTimeout);
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 0);
		Result<Json> document = JsonUtils::Parse(FileSystem::ReadText(output).ValueOr(std::string()));
		REQUIRE(document.IsOk());
		CHECK((*document)["succeeded"] == 2);
		CHECK(FileSystem::ReadText(project / "Assets" / "Scenes" / "Main.scene").ValueOr(std::string()).find("Floor") != std::string::npos);

		REQUIRE(FileSystem::WriteText(batch, R"({"fileVersion":1,"steps":[{"method":"entity.rename","params":{"entity":"Nobody","name":"x"}}]})").IsOk());
		result = Process::Run(Tests::GetEditorExecutable(), { "--project", project.generic_string(), "--headless", "--no-gpu", "--exec", batch.generic_string(), "--exec-output", output.generic_string() }, {}, RunTimeout);
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 1);
		CHECK(FileSystem::ReadText(output).ValueOr(std::string()).find("EntityNotFound") != std::string::npos);

		// Invalid arguments exit with 2; a locked project with 3.
		result = Process::Run(Tests::GetEditorExecutable(), { "--headless", "--serve", "--no-gpu" }, {}, RunTimeout);
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 2);
		Result<FileLock> lock = FileLock::TryAcquire(SessionFile::GetLockPath(project));
		REQUIRE(lock.IsOk());
		result = Process::Run(Tests::GetEditorExecutable(), { "--project", project.generic_string(), "--headless", "--no-gpu", "--frames", "1" }, {}, RunTimeout);
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 3);
		CHECK(result->StdOut.find("open in another editor") != std::string::npos);
		lock->Release();

		// The catalogue dump needs no project.
		result = Process::Run(Tests::GetEditorExecutable(), { "--dump-commands", (directory / "catalog.json").generic_string() }, {}, RunTimeout);
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 0);
		Result<Json> catalog = JsonUtils::Parse(FileSystem::ReadText(directory / "catalog.json").ValueOr(std::string()));
		REQUIRE(catalog.IsOk());
		CHECK((*catalog)["commands"].size() > 90);
	}

	TEST_CASE("Remote: the editor reads the engine's command-line options")
	{
		Tests::TemporaryDirectory directory("MelaphyreEditorOptions");
		for (const char* threads : { "many", "-1", "65" })
		{
			Result<ProcessResult> result = Process::Run(Tests::GetEditorExecutable(), { "--headless", "--no-gpu", "--frames", "1", "--physics-threads", threads }, {}, RunTimeout);
			REQUIRE(result.IsOk());
			INFO(threads << ": " << result->StdOut << result->StdErr);
			CHECK(result->ExitCode == 2);
			CHECK(result->StdErr.find("--physics-threads") != std::string::npos);
		}
		const std::filesystem::path project = directory / "Game";
		Result<ProcessResult> result = Process::Run(Tests::GetEditorExecutable(), { "--new-project", project.generic_string(), "--template", "Empty", "--headless", "--no-gpu", "--frames", "1", "--physics-threads", "3" }, {}, RunTimeout);
		REQUIRE(result.IsOk());
		INFO(result->StdOut << result->StdErr);
		CHECK(result->ExitCode == 0);
		CHECK(result->StdOut.find(", 3 worker threads)") != std::string::npos);
	}

	TEST_CASE("Remote: the editor prints its build identity and logs to --log-file")
	{
		Result<ProcessResult> version = Process::Run(Tests::GetEditorExecutable(), { "--version" }, {}, RunTimeout);
		REQUIRE(version.IsOk());
		CHECK(version->ExitCode == 0);
		Result<ReportedBuild> build = ParseVersionOutput(version->StdOut);
		REQUIRE_MESSAGE(build.IsOk(), version->StdOut);
		CHECK(build->Identity == GetBuildInfo().Identity);
		CHECK(version->StdOut.find("\"product\":\"Melaphyre-Editor\"") != std::string::npos);

		Tests::TemporaryDirectory directory("MelaphyreEditorLog");
		const std::filesystem::path log = directory / "editor.log";
		Result<ProcessResult> run = Process::Run(Tests::GetEditorExecutable(), { "--new-project", (directory / "Game").generic_string(), "--template", "Empty", "--headless", "--no-gpu", "--frames", "1", "--log-file", log.generic_string() }, {}, RunTimeout);
		REQUIRE(run.IsOk());
		INFO(run->StdOut << run->StdErr);
		CHECK(run->ExitCode == 0);
		const std::string text = FileSystem::ReadText(log).ValueOr(std::string());
		CHECK(text.find(fmt::format("Melaphyre {}", GetBuildInfo().Identity)) != std::string::npos);
		CHECK(text.find("Editor started (headless)") != std::string::npos);
	}
}
