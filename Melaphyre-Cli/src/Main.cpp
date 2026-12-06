#include "CliEditor.h"
#include "CliMcpBridge.h"

#include "Commands/Builtin/BuiltinCommands.h"
#include "Commands/CommandCatalog.h"
#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "Remote/BatchFile.h"
#include "Remote/CliMessages.h"
#include "Remote/CliParams.h"
#include "Remote/LineFramer.h"
#include "Remote/McpServer.h"

#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Version.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <thread>
#include <vector>

// The `melaphyre` command-line client (Docs/Design/RemoteControl.md §8): calls editor commands over
// JSON-RPC (starting a headless editor when needed), runs batch files, and serves MCP on stdio.

namespace Melaphyre::Cli {

	namespace {

		constexpr std::string_view Usage = R"(Usage: melaphyre <command> [arguments] [options]

Commands:
  new <dir> [--template 3DStarter|Empty] [--name NAME] [--gui]
                           Create a project and start its editor (same as call project.create)
  call <method> [params]   Run an editor command. params: one JSON object, key=value pairs
                           (values parsed as JSON when they parse; dotted keys nest),
                           @file.json, or - (stdin). Example:
                             melaphyre call entity.create name=Player preset=Capsule position=[0,1,0]
  batch <file.json>        Run a batch file ({"fileVersion": 1, "steps": [...]}, see editor.batch)
  start [--gui]            Start an editor for the project and wait until it serves
  stop [--save all|none] [--force]
                           Quit the project's editor
  status                   Show the running editor (editor.info); never starts one
  log [--since N] [--limit N] [--level LEVEL]
                           Print log entries (log.read)
  screenshot [--view game|scene] [--out FILE] [--width N --height N]
                           Save a screenshot (needs the scene renderer)
  commands [family]        List the commands (offline)
  describe <command>       Show a command's description and schemas (offline)
  mcp [--project DIR] [--root DIR]
                           Serve the Model Context Protocol on stdin/stdout
  version                  Print the version

The project is --project DIR, else $MELAPHYRE_PROJECT, else the nearest folder (here or above)
with exactly one .mproj file. Commands that name their project need none of these: new,
call project.create and call project.open {path} start (or find) the editor of the project they
name; commands, describe and version run offline. call, batch, log, screenshot and start start a
headless editor when none runs (unless --no-start); it exits after 15 minutes without requests.
status and stop never start one. Exit codes: 0 success, 1 the editor reported an error, 2 usage
error, 3 no editor reachable, 4 timeout, 5 authentication failed, 6 protocol error.
On Windows PowerShell 5, pass parameters as key=value, @file.json or stdin (it strips quotes).
)";

		struct Options
		{
			std::optional<std::filesystem::path> Project;
			std::chrono::milliseconds Timeout{ 600000 };
			bool Json = false;
			bool Quiet = false;
			ConnectOptions Connect;
		};

		void PrintError(const CommandError& error)
		{
			std::string text = fmt::format("melaphyre: error {} {}: {}\n", static_cast<int32_t>(error.Code), JsonUtils::GetString(error.Data, "name").value_or(std::string(ErrorCodeName(error.Code))), error.Message);
			if (const std::optional<std::string> hint = JsonUtils::GetString(error.Data, "hint"))
				text += fmt::format("hint: {}\n", *hint);
			if (const Json* errors = JsonUtils::Find(error.Data, "errors"); errors && errors->is_array())
			{
				for (const Json& violation : *errors)
					text += fmt::format("  {}: {}\n", JsonUtils::GetString(violation, "pointer").value_or(""), JsonUtils::GetString(violation, "message").value_or(""));
			}
			std::fputs(text.c_str(), stderr);
		}

		int Fail(const CliFailure& failure)
		{
			std::fprintf(stderr, "melaphyre: %s\n", failure.Message.c_str());
			return failure.ExitCode;
		}

		int UsageError(std::string_view message)
		{
			std::fprintf(stderr, "melaphyre: %.*s\nRun 'melaphyre help' for usage.\n", static_cast<int>(message.size()), message.data());
			return ExitCode::Usage;
		}

		// Long strings (base64 images, scene YAML) are shortened in human output.
		Json Shorten(const Json& value)
		{
			if (value.is_string() && value.get_ref<const std::string&>().size() > 2000)
				return value.get<std::string>().substr(0, 200) + fmt::format("...({} bytes)", value.get_ref<const std::string&>().size());
			if (value.is_array())
			{
				Json array = Json::array();
				for (const Json& element : value)
					array.push_back(Shorten(element));
				return array;
			}
			if (value.is_object())
			{
				Json object = Json::object();
				for (const auto& [key, element] : value.items())
					object[key] = Shorten(element);
				return object;
			}
			return value;
		}

		void PrintResult(const Options& options, const Json& result)
		{
			const std::string text = options.Json ? JsonUtils::Dump(result) : JsonUtils::DumpPretty(Shorten(result));
			std::fwrite(text.data(), 1, text.size(), stdout);
			std::fputc('\n', stdout);
			std::fflush(stdout);
		}

		std::variant<Connection, CliFailure> Connect(Options& options, bool allowStart)
		{
			if (!options.Connect.Port)
			{
				std::optional<std::filesystem::path> project = options.Project ? options.Project : FindProject(std::filesystem::current_path());
				if (!project)
					return CliFailure{ ExitCode::Usage, "No project: pass --project DIR, set MELAPHYRE_PROJECT, or run inside a project folder (create one with: melaphyre new DIR)" };
				std::variant<std::filesystem::path, CliFailure> resolved = ResolveProject(*project);
				if (const CliFailure* failure = std::get_if<CliFailure>(&resolved))
					return *failure;
				options.Connect.Project = std::get<std::filesystem::path>(resolved);
			}
			options.Connect.AllowStart = allowStart && options.Connect.AllowStart;
			std::variant<Connection, CliFailure> connection = ConnectToEditor(options.Connect);
			if (const Connection* connected = std::get_if<Connection>(&connection); connected && connected->Started && !options.Quiet)
			{
				CliMessages::StartedEditor started;
				started.Pid = connected->Session.Pid;
				started.Windowed = options.Connect.Gui;
				std::fprintf(stderr, "%s\n", CliMessages::DescribeStartedEditor(started).c_str());
			}
			return connection;
		}

		// Runs one command and prints its result; returns the exit code.
		int Call(Options& options, RpcClient& client, std::string_view method, const Json& params)
		{
			RpcCallResult call = client.Call(method, params, options.Timeout);
			switch (call.Failure)
			{
				case RpcFailure::None: break;
				case RpcFailure::Timeout: return Fail({ ExitCode::Timeout, call.Message });
				case RpcFailure::Disconnected: return Fail({ ExitCode::NoEditor, call.Message });
				case RpcFailure::Protocol: return Fail({ ExitCode::ProtocolError, call.Message });
			}
			if (!call.Response.IsOk())
			{
				if (options.Json)
					PrintResult(options, Json{ { "error", call.Response.Error->ToJson() } });
				else
					PrintError(*call.Response.Error);
				return ExitCode::EditorError;
			}
			PrintResult(options, call.Response.Result);
			return ExitCode::Success;
		}

		int RunCommand(Options& options, std::string_view method, const Json& params, bool allowStart = true)
		{
			std::variant<Connection, CliFailure> connection = Connect(options, allowStart);
			if (const CliFailure* failure = std::get_if<CliFailure>(&connection))
				return Fail(*failure);
			return Call(options, std::get<Connection>(connection).Client, method, params);
		}

		// An error the CLI found itself, printed like the editor's.
		int ReportError(const Options& options, const CommandError& error)
		{
			if (options.Json)
				PrintResult(options, Json{ { "error", error.ToJson() } });
			else
				PrintError(error);
			return ExitCode::EditorError;
		}

		// The parameters checked against the command's own schema, as the editor would check them.
		std::optional<CommandError> ValidateParams(std::string_view method, const Json& params)
		{
			CommandRegistry catalog;
			RegisterBuiltinCommands(catalog);
			const CommandSpec* specification = catalog.Find(method);
			if (!specification)
				return CommandError::Make(ErrorCode::InternalError, fmt::format("the catalogue has no command '{}'", method));
			return CommandRegistry::ValidateParams(*specification, params);
		}

		// A command's "path" parameter made absolute from the working directory (as the editor resolves
		// it from its own); "Games/Tetris/" is the folder itself.
		std::filesystem::path ResolvePathParam(const Json& params)
		{
			std::filesystem::path path = FileSystem::FromUTF8(JsonUtils::GetString(params, "path").value_or(std::string()));
			std::error_code error;
			const std::filesystem::path absolute = std::filesystem::absolute(path, error);
			if (!error)
				path = absolute.lexically_normal();
			if (!path.has_filename() && path.has_parent_path())
				path = path.parent_path();
			return path;
		}

		// project.create names its own project, so it needs no --project: a new editor creates the project
		// (--new-project) and keeps serving it, and the result is project.info, as for the command run in
		// an editor (RemoteControl.md §8.3). With --port the connected editor creates it.
		int CreateProject(Options& options, const Json& params)
		{
			if (options.Connect.Port)
				return RunCommand(options, "project.create", params);
			if (std::optional<CommandError> invalid = ValidateParams("project.create", params))
				return ReportError(options, *invalid);
			const std::filesystem::path directory = ResolvePathParam(params);
			const std::string name = JsonUtils::GetString(params, "name").value_or(FileSystem::ToUTF8(directory.filename()));
			// The editor's own checks, so a refusal reads like the command's instead of a failed start.
			if (std::optional<CommandError> refused = EditorContext::CheckNewProject(directory, name))
				return ReportError(options, *refused);

			std::vector<std::string> arguments = { "--new-project", FileSystem::ToUTF8(directory), "--template", JsonUtils::GetString(params, "template").value_or("3DStarter"), "--name", name };
			std::variant<Connection, CliFailure> connection = LaunchEditor(options.Connect, directory, std::move(arguments));
			if (const CliFailure* failure = std::get_if<CliFailure>(&connection))
				return Fail(*failure);
			Connection& connected = std::get<Connection>(connection);
			if (connected.Started && !options.Quiet)
			{
				CliMessages::StartedEditor started;
				started.Pid = connected.Session.Pid;
				started.Windowed = options.Connect.Gui;
				started.CreatedProject = true;
				started.Project = directory;
				std::fprintf(stderr, "%s\n", CliMessages::DescribeStartedEditor(started).c_str());
			}
			return Call(options, connected.Client, "project.info", Json::object());
		}

		// project.open names its own project: the CLI connects to that project's editor (starting one when
		// none runs) and returns project.info. With --port the connected editor switches projects.
		int OpenProject(Options& options, const Json& params)
		{
			if (options.Connect.Port)
				return RunCommand(options, "project.open", params);
			if (std::optional<CommandError> invalid = ValidateParams("project.open", params))
				return ReportError(options, *invalid);
			const std::filesystem::path path = ResolvePathParam(params);
			std::variant<std::filesystem::path, CliFailure> project = ResolveProject(path);
			if (const CliFailure* failure = std::get_if<CliFailure>(&project))
			{
				CommandError notFound = CommandError::Make(ErrorCode::NotFound, failure->Message, "Create a project with: melaphyre new <dir>");
				notFound.WithData("kind", "project").WithData("name", FileSystem::ToUTF8(path));
				return ReportError(options, notFound);
			}
			options.Project = std::get<std::filesystem::path>(project);
			return RunCommand(options, "project.info", Json::object());
		}

		Result<std::string> ReadStdin()
		{
			Platform::SetBinaryStandardStreams();
			std::string text;
			char buffer[65536];
			for (;;)
			{
				const size_t count = std::fread(buffer, 1, sizeof(buffer), stdin);
				text.append(buffer, count);
				if (count < sizeof(buffer))
					break;
			}
			if (std::ferror(stdin))
				return Error("reading stdin failed");
			return text;
		}

		int RunMcp(Options& options, const std::filesystem::path& root)
		{
			// stdout carries protocol messages only: nothing else in this process writes to it.
			Platform::SetBinaryStandardStreams();
			CommandRegistry catalog;
			RegisterBuiltinCommands(catalog);

			ConnectOptions connect = options.Connect;
			connect.ParentPid = Process::GetCurrentProcessID();
			if (options.Project)
			{
				std::variant<std::filesystem::path, CliFailure> resolved = ResolveProject(*options.Project);
				if (const CliFailure* failure = std::get_if<CliFailure>(&resolved))
					return Fail(*failure);
				connect.Project = std::get<std::filesystem::path>(resolved);
			}
			CliMcpBridge bridge(connect, root);
			McpServer server(catalog, bridge, std::string(VersionString));

			auto respond = [&server](std::string_view line) {
				if (std::optional<std::string> reply = server.HandleLine(line))
				{
					reply->push_back('\n');
					std::fwrite(reply->data(), 1, reply->size(), stdout);
					std::fflush(stdout);
				}
			};
			auto overflow = [] {
				const std::string reply = R"({"jsonrpc":"2.0","id":null,"error":{"code":-32600,"message":"Invalid request: message too large"}})"
										  "\n";
				std::fwrite(reply.data(), 1, reply.size(), stdout);
				std::fflush(stdout);
			};

			// Line by line (fread() would wait for a full buffer), so each request is answered as soon
			// as it arrives; getline keeps bytes after a stray NUL, which fgets()+strlen would drop.
			LineFramer framer(64ull * 1024 * 1024);
			std::string line;
			while (std::getline(std::cin, line))
			{
				line.push_back('\n');
				framer.Append(line, respond, overflow);
			}
			if (std::optional<std::string> rest = framer.TakeRemainder())
				respond(*rest);
			bridge.Shutdown();
			return ExitCode::Success;
		}

		int Main(int argc, char** argv)
		{
			CommandLine commandLine("melaphyre", "Command-line client for the Melaphyre editor.");
			commandLine.AddFlag("version", "Print the version and exit");
			commandLine.AddOption("project", "DIR", "Project folder (default: $MELAPHYRE_PROJECT, else the nearest folder with a .mproj file)");
			commandLine.AddOption("timeout", "SECONDS", "Seconds to wait for an answer (default 600; 0 = no limit)");
			commandLine.AddFlag("json", "Machine output: the result (or {\"error\": ...}) as one JSON line");
			commandLine.AddFlag("no-start", "Do not start an editor when none is running");
			commandLine.AddFlag("gui", "Start the windowed editor instead of a headless one");
			commandLine.AddOption("port", "N", "Connect to this port (with --token) instead of using the session file");
			commandLine.AddOption("token", "HEX", "Session token for --port");
			commandLine.AddOption("editor", "PATH", "The editor executable (default: next to melaphyre, or $MELAPHYRE_EDITOR)");
			commandLine.AddOption("startup-timeout", "SECONDS", "Seconds to wait for a started editor (default 300)");
			commandLine.AddOption("root", "DIR", "mcp: folder that relative project paths start from (default: the working directory)");
			commandLine.AddOption("template", "NAME", "new: 3DStarter (default: camera, light, sky, post-processing) or Empty");
			commandLine.AddOption("name", "NAME", "new: the project's name (default: the folder name)");
			commandLine.AddOption("save", "all|none", "stop: save the open scene first");
			commandLine.AddFlag("force", "stop: quit even with unsaved changes (they go to Library/Recovery)");
			commandLine.AddOption("since", "SEQ", "log: entries after this sequence number");
			commandLine.AddOption("limit", "N", "log: at most N entries");
			commandLine.AddOption("level", "LEVEL", "log: only this level and above (trace, debug, info, warn, error)");
			commandLine.AddOption("view", "game|scene", "screenshot: the view to capture");
			commandLine.AddOption("out", "FILE", "screenshot: the PNG to write (default screenshot.png)");
			commandLine.AddOption("width", "N", "screenshot: width in pixels");
			commandLine.AddOption("height", "N", "screenshot: height in pixels");
			commandLine.AddFlag("quiet", "No progress messages on stderr");

			if (Result<void> parsed = commandLine.Parse(argc, argv); parsed.IsError())
				return UsageError(parsed.GetError());

			const std::vector<std::string>& arguments = commandLine.GetPositionalArguments();
			if (commandLine.Has("version") || (!arguments.empty() && arguments.front() == "version"))
			{
				fmt::print("melaphyre {}\n", VersionString);
				return ExitCode::Success;
			}
			if (commandLine.Has("help") || arguments.empty() || arguments.front() == "help")
			{
				fmt::print("{}\n{}", Usage, commandLine.GetHelpText());
				return ExitCode::Success;
			}

			Options options;
			if (std::optional<std::string> project = commandLine.GetValue("project"))
				options.Project = FileSystem::FromUTF8(*project);
			if (std::optional<std::string> timeout = commandLine.GetValue("timeout"))
			{
				Result<uint32_t> seconds = CommandLine::ParseInteger<uint32_t>(*timeout);
				if (seconds.IsError())
					return UsageError(fmt::format("--timeout: {}", seconds.GetError()));
				options.Timeout = std::chrono::seconds(*seconds);
			}
			options.Json = commandLine.Has("json");
			options.Quiet = commandLine.Has("quiet");
			options.Connect.AllowStart = !commandLine.Has("no-start");
			options.Connect.Gui = commandLine.Has("gui");
			if (std::optional<std::string> editor = commandLine.GetValue("editor"))
				options.Connect.Editor = FileSystem::FromUTF8(*editor);
			if (std::optional<std::string> port = commandLine.GetValue("port"))
			{
				Result<uint16_t> value = CommandLine::ParseInteger<uint16_t>(*port);
				if (value.IsError() || !commandLine.Has("token"))
					return UsageError("--port needs a port number and --token");
				options.Connect.Port = *value;
				options.Connect.Token = *commandLine.GetValue("token");
			}
			if (std::optional<std::string> startup = commandLine.GetValue("startup-timeout"))
			{
				Result<uint32_t> seconds = CommandLine::ParseInteger<uint32_t>(*startup);
				if (seconds.IsError() || *seconds == 0)
					return UsageError("--startup-timeout needs a positive number of seconds");
				options.Connect.StartupTimeout = std::chrono::seconds(*seconds);
			}

			const std::string& command = arguments.front();
			const std::vector<std::string> rest(arguments.begin() + 1, arguments.end());

			if (command == "call")
			{
				if (rest.empty())
					return UsageError("call needs a command name, e.g. melaphyre call editor.info");
				CliParams::ReadFile readFile = [](const std::filesystem::path& file) { return FileSystem::ReadText(file); };
				CliParams::ReadInput readStdin = [] { return ReadStdin(); };
				Expected<Json> params = CliParams::Parse(std::vector<std::string>(rest.begin() + 1, rest.end()), readFile, readStdin);
				if (!params)
					return UsageError(params.GetError().Message + (JsonUtils::GetString(params.GetError().Data, "hint") ? "\n" + *JsonUtils::GetString(params.GetError().Data, "hint") : std::string()));
				// These two name their project themselves: no --project is needed (or used).
				if (rest.front() == "project.create")
					return CreateProject(options, *params);
				if (rest.front() == "project.open")
					return OpenProject(options, *params);
				return RunCommand(options, rest.front(), *params);
			}
			if (command == "new")
			{
				if (rest.size() != 1)
					return UsageError("new needs the project folder, e.g. melaphyre new Games/Dodger");
				Json params = Json{ { "path", rest.front() } };
				if (std::optional<std::string> projectTemplate = commandLine.GetValue("template"))
					params["template"] = *projectTemplate;
				if (std::optional<std::string> name = commandLine.GetValue("name"))
					params["name"] = *name;
				return CreateProject(options, params);
			}
			if (command == "batch")
			{
				if (rest.size() != 1)
					return UsageError("batch needs one file");
				Expected<Json> params = BatchFile::Load(FileSystem::FromUTF8(rest.front()));
				if (!params)
					return UsageError(params.GetError().Message);
				std::variant<Connection, CliFailure> connection = Connect(options, true);
				if (const CliFailure* failure = std::get_if<CliFailure>(&connection))
					return Fail(*failure);
				RpcCallResult call = std::get<Connection>(connection).Client.Call("editor.batch", *params, options.Timeout);
				if (call.Failure != RpcFailure::None)
					return Fail({ call.Failure == RpcFailure::Timeout ? ExitCode::Timeout : call.Failure == RpcFailure::Disconnected ? ExitCode::NoEditor
																																	 : ExitCode::ProtocolError,
						call.Message });
				if (!call.Response.IsOk())
				{
					if (options.Json)
						PrintResult(options, Json{ { "error", call.Response.Error->ToJson() } });
					else
						PrintError(*call.Response.Error);
					return ExitCode::EditorError;
				}
				PrintResult(options, call.Response.Result);
				return JsonUtils::GetInteger(call.Response.Result, "failed").value_or(0) == 0 ? ExitCode::Success : ExitCode::EditorError;
			}
			if (command == "start")
			{
				std::variant<Connection, CliFailure> connection = Connect(options, true);
				if (const CliFailure* failure = std::get_if<CliFailure>(&connection))
					return Fail(*failure);
				const Connection& connected = std::get<Connection>(connection);
				if (!options.Quiet && !connected.Started)
					std::fprintf(stderr, "An editor (pid %u) already serves this project\n", connected.Session.Pid);
				PrintResult(options, Json{ { "pid", connected.Session.Pid }, { "port", connected.Session.Port }, { "mode", connected.Session.Mode }, { "started", connected.Started } });
				return ExitCode::Success;
			}
			if (command == "stop")
			{
				std::variant<Connection, CliFailure> connection = Connect(options, false);
				if (const CliFailure* failure = std::get_if<CliFailure>(&connection))
					return Fail(*failure);
				Connection& connected = std::get<Connection>(connection);
				Json params = Json{ { "save", commandLine.GetValue("save").value_or("none") }, { "force", commandLine.Has("force") } };
				const int code = Call(options, connected.Client, "editor.quit", params);
				if (code != ExitCode::Success || connected.Session.Pid == 0)
					return code;
				// Wait (bounded) for the process to end so a following `start` finds the project free.
				const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
				while (Process::IsProcessAlive(connected.Session.Pid) && std::chrono::steady_clock::now() < deadline)
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
				return Process::IsProcessAlive(connected.Session.Pid) ? Fail({ ExitCode::Timeout, "The editor did not exit within 30 s" }) : ExitCode::Success;
			}
			if (command == "status")
				return RunCommand(options, "editor.info", Json::object(), false);
			if (command == "log")
			{
				Json params = Json::object();
				for (const char* key : { "since", "limit" })
				{
					if (std::optional<std::string> value = commandLine.GetValue(key))
					{
						Result<uint64_t> number = CommandLine::ParseInteger<uint64_t>(*value);
						if (number.IsError())
							return UsageError(fmt::format("--{}: {}", key, number.GetError()));
						params[key] = *number;
					}
				}
				if (std::optional<std::string> level = commandLine.GetValue("level"))
				{
					const std::vector<std::string> levels = { "trace", "debug", "info", "warn", "error", "critical" };
					const auto found = std::find(levels.begin(), levels.end(), *level);
					if (found == levels.end())
						return UsageError("--level must be trace, debug, info, warn or error");
					params["levels"] = std::vector<std::string>(found, levels.end());
				}
				return RunCommand(options, "log.read", params);
			}
			if (command == "screenshot")
			{
				std::error_code error;
				const std::filesystem::path out = std::filesystem::absolute(FileSystem::FromUTF8(commandLine.GetValue("out").value_or("screenshot.png")), error);
				Json params = Json{ { "path", FileSystem::ToUTF8(out) }, { "returnData", false } };
				if (std::optional<std::string> view = commandLine.GetValue("view"))
					params["view"] = *view;
				for (const char* key : { "width", "height" })
				{
					if (std::optional<std::string> value = commandLine.GetValue(key))
					{
						Result<uint32_t> number = CommandLine::ParseInteger<uint32_t>(*value);
						if (number.IsError())
							return UsageError(fmt::format("--{}: {}", key, number.GetError()));
						params[key] = *number;
					}
				}
				return RunCommand(options, "view.screenshot", params);
			}
			if (command == "commands" || command == "describe")
			{
				CommandRegistry catalog;
				RegisterBuiltinCommands(catalog);
				if (command == "describe")
				{
					if (rest.size() != 1)
						return UsageError("describe needs one command name");
					std::string name = rest.front();
					std::replace(name.begin(), name.end(), '_', '.');
					const CommandSpec* specification = catalog.Find(name);
					if (!specification)
					{
						const std::vector<std::string> close = catalog.SuggestNames(name);
						return UsageError(fmt::format("unknown command '{}'{}", name, close.empty() ? std::string() : fmt::format("; did you mean {}?", Suggestions::Join(close))));
					}
					PrintResult(options, CommandCatalog::Describe(*specification));
					return ExitCode::Success;
				}
				const std::string family = rest.empty() ? std::string() : rest.front();
				if (options.Json)
				{
					Json commands = Json::array();
					for (const CommandSpec* specification : catalog.GetCommands())
					{
						if (family.empty() || specification->GetFamily() == family)
							commands.push_back(CommandCatalog::Summarize(*specification, false));
					}
					PrintResult(options, Json{ { "commands", std::move(commands) } });
					return ExitCode::Success;
				}
				for (const CommandSpec* specification : catalog.GetCommands())
				{
					if (family.empty() || specification->GetFamily() == family)
						fmt::print("{:<28} {}\n", specification->Name, specification->Summary);
				}
				return ExitCode::Success;
			}
			if (command == "mcp")
			{
				std::error_code error;
				const std::filesystem::path root = commandLine.GetValue("root") ? std::filesystem::absolute(FileSystem::FromUTF8(*commandLine.GetValue("root")), error) : std::filesystem::current_path(error);
				return RunMcp(options, root);
			}
			return UsageError(fmt::format("unknown command '{}'", command));
		}

	}

}

int main(int argc, char** argv)
{
	Melaphyre::Platform::DisableErrorDialogs();
#if defined(SIGPIPE)
	// A client that goes away must not kill us mid-write (the MCP host closing stdout).
	std::signal(SIGPIPE, SIG_IGN);
#endif
	Melaphyre::Platform::EnableUTF8ConsoleOutput();
	return Melaphyre::Cli::Main(argc, argv);
}
