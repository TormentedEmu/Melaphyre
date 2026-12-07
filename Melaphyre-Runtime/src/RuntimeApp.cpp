#include "RuntimeLayer.h"

#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/Engine/VerificationReport.h"
#include "Melaphyre/Project/Project.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <system_error>

namespace Melaphyre {

	namespace {

		// Exported games keep their project next to the executable: <exe dir>/Game/ (Architecture §4.16).
		constexpr std::string_view GameFolderName = "Game";
		// Test runs end after this many frames when the game never calls Application.Quit (ten minutes
		// of game time at 60 frames per second).
		constexpr uint64_t DefaultTimeoutFrames = 36'000;
		constexpr uint32_t DefaultProfileFrames = 300;
		// math.random seed of test runs, so they repeat exactly.
		constexpr int64_t TestRandomSeed = 1;

		// Reports a usage error like ParseApplicationCommandLine does (the executable's own output).
		int ReportUsageError(const CommandLine& commandLine, std::string_view message)
		{
			fmt::print(stderr, "{}: {}\nRun '{} --help' for the list of options.\n", commandLine.GetProgramName(), message, commandLine.GetProgramName());
			std::fflush(stderr);
			return 2;
		}

		struct GameLocation
		{
			Ref<Project> GameProject;
			AssetDatabaseMode Assets = AssetDatabaseMode::Auto;
		};

		// --project: a source project (editor asset mode: .meta files, plugins built from source) or an
		// exported Game folder (it keeps runtime mode). Otherwise the exported game next to the executable.
		Result<GameLocation> LocateGame(const std::optional<std::string>& projectArgument)
		{
			if (projectArgument)
			{
				const std::filesystem::path path = FileSystem::FromUTF8(*projectArgument);
				Result<Ref<Project>> project = Project::Load(path);
				if (project.IsError())
					return Error("cannot open the project '{}': {}", *projectArgument, project.GetError());
				return GameLocation{ std::move(*project), AssetDatabaseMode::Auto };
			}

			Result<std::filesystem::path> executableDirectory = FileSystem::GetExecutableDirectory();
			if (executableDirectory.IsError())
				return Error("cannot find the game: {}", executableDirectory.GetError());
			const std::filesystem::path gameDirectory = *executableDirectory / GameFolderName;
			if (!FileSystem::IsDirectory(gameDirectory))
				return Error("there is no game to run: '{}' does not exist (export the game from the editor, or run a project with --project <path>)", gameDirectory);
			if (!FileSystem::Exists(gameDirectory / RuntimeAssetManager::ArchiveFileName) && !FileSystem::Exists(gameDirectory / RuntimeAssetManager::RegistryFileName))
				return Error("the game in '{}' is incomplete: {} is missing (export it again)", gameDirectory, RuntimeAssetManager::ArchiveFileName);
			Result<Ref<Project>> project = Project::Load(gameDirectory);
			if (project.IsError())
				return Error("cannot open the game: {}", project.GetError());
			return GameLocation{ std::move(*project), AssetDatabaseMode::Runtime };
		}

		// --scene accepts asset reference text or a file path inside the project.
		Result<std::string> ToSceneReference(const std::string& argument, const Project& project)
		{
			const std::filesystem::path path = FileSystem::FromUTF8(argument);
			if (!path.has_root_path())
				return argument;
			const std::filesystem::path relative = path.lexically_normal().lexically_relative(project.GetProjectDirectory().lexically_normal());
			if (relative.empty() || *relative.begin() == "..")
				return Error("--scene '{}' is not inside the project '{}'", argument, project.GetProjectDirectory());
			std::string reference = FileSystem::ToUTF8(relative);
			std::replace(reference.begin(), reference.end(), '\\', '/');
			return reference;
		}

		bool IsNotAlphanumeric(char character)
		{
			return !std::isalnum(static_cast<unsigned char>(character));
		}

		// The port of a network option ("7777"); `minimum` is 0 for servers (any free port), 1 for clients.
		Result<uint16_t> ParsePort(std::string_view text, uint16_t minimum, std::string_view option)
		{
			Result<uint32_t> port = CommandLine::ParseInteger<uint32_t>(text);
			if (port.IsError() || *port < minimum || *port > 65535)
				return Error("Invalid value for --{}: '{}' is not a port ({} to 65535)", option, text, minimum);
			return static_cast<uint16_t>(*port);
		}

		// --profile PATH, --profile-frames N and --profile-format capture|chrome.
		Result<void> ReadProfileOptions(const CommandLine& commandLine, RuntimeSpecification& runtime)
		{
			const std::optional<std::string> file = commandLine.GetValue("profile");
			if (!file)
			{
				if (commandLine.Has("profile-frames") || commandLine.Has("profile-format"))
					return Error("--profile-frames and --profile-format need --profile");
				return {};
			}
			if (file->empty())
				return Error("Invalid value for --profile: the path is empty");
			std::error_code error;
			runtime.ProfileFile = std::filesystem::absolute(FileSystem::FromUTF8(*file), error).lexically_normal();
			runtime.ProfileFrames = DefaultProfileFrames;
			if (std::optional<std::string> frames = commandLine.GetValue("profile-frames"))
			{
				Result<uint32_t> count = CommandLine::ParseInteger<uint32_t>(*frames);
				if (count.IsError() || *count == 0 || *count > Profiler::MaxCaptureFrames)
					return Error("Invalid value for --profile-frames: {}", count.IsError() ? count.GetError() : fmt::format("must be 1 to {} (got {})", Profiler::MaxCaptureFrames, *count));
				runtime.ProfileFrames = *count;
			}
			if (std::optional<std::string> format = commandLine.GetValue("profile-format"))
			{
				if (*format != "capture" && *format != "chrome")
					return Error("Invalid value for --profile-format: '{}' (capture or chrome)", *format);
				runtime.ProfileChromeTrace = *format == "chrome";
			}
			return {};
		}

		// --server, --host, --connect ADDRESS[:PORT], --port N and --quit-on-disconnect.
		Result<void> ReadNetworkOptions(const CommandLine& commandLine, RuntimeSpecification& runtime)
		{
			const int roles = (commandLine.Has("server") ? 1 : 0) + (commandLine.Has("host") ? 1 : 0) + (commandLine.Has("connect") ? 1 : 0);
			if (roles > 1)
				return Error("--server, --host and --connect cannot be combined: a run has one network role");
			if (roles == 1 && runtime.DemoScene)
				return Error("--demo-scene runs no game: it cannot be combined with --server, --host or --connect");
			if (commandLine.Has("server"))
				runtime.Network = RuntimeNetworkRole::Server;
			else if (commandLine.Has("host"))
				runtime.Network = RuntimeNetworkRole::Host;
			else if (std::optional<std::string> connect = commandLine.GetValue("connect"))
			{
				runtime.Network = RuntimeNetworkRole::Client;
				// ADDRESS or ADDRESS:PORT (IPv4 addresses and host names have no other colon).
				const size_t colon = connect->rfind(':');
				runtime.NetworkAddress = connect->substr(0, colon);
				if (colon != std::string::npos)
				{
					if (commandLine.Has("port"))
						return Error("--connect {} already names a port: drop --port", *connect);
					Result<uint16_t> port = ParsePort(std::string_view(*connect).substr(colon + 1), 1, "connect");
					if (port.IsError())
						return Error(port.GetError());
					runtime.NetworkPort = *port;
				}
				if (runtime.NetworkAddress.empty())
					return Error("Invalid value for --connect: the address is empty");
			}
			if (std::optional<std::string> port = commandLine.GetValue("port"))
			{
				if (runtime.Network == RuntimeNetworkRole::None)
					return Error("--port needs --server, --host or --connect");
				Result<uint16_t> value = ParsePort(*port, runtime.Network == RuntimeNetworkRole::Client ? 1 : 0, "port");
				if (value.IsError())
					return Error(value.GetError());
				runtime.NetworkPort = *value;
			}
			runtime.QuitOnDisconnect = commandLine.Has("quit-on-disconnect");
			if (runtime.QuitOnDisconnect && runtime.Network != RuntimeNetworkRole::Client)
				return Error("--quit-on-disconnect needs --connect");
			return {};
		}

		// A file of its own for each test run (Prefs, input binding overrides), so runs never see each other's
		// values or the player's: "<temp>/Melaphyre-<project>-<process>.<extension>".
		std::optional<std::filesystem::path> MakeTestFile(const Project& project, std::string_view extension)
		{
			std::error_code error;
			const std::filesystem::path directory = std::filesystem::temp_directory_path(error);
			if (error)
			{
				MP_WARN("Test run: no temporary directory ({}); the project's {} file is used", error.message(), extension);
				return std::nullopt;
			}
			std::string name = project.GetSettings().Name;
			std::replace_if(name.begin(), name.end(), IsNotAlphanumeric, '_');
			return directory / FileSystem::FromUTF8(fmt::format("Melaphyre-{}-{}.{}", name, Process::GetCurrentProcessID(), extension));
		}

	}

	class RuntimeApplication : public Application
	{
	public:
		RuntimeApplication(const ApplicationSpecification& specification, const EngineSpecification& engine, const RuntimeSpecification& runtime)
			: Application(specification)
		{
			PushLayer<EngineLayer>(engine);
			PushLayer<RuntimeLayer>(runtime);
		}
	};

	ApplicationLaunch CreateApplication(const ApplicationCommandLineArgs& args)
	{
		ApplicationSpecification specification;
		specification.Name = "Melaphyre Runtime";

		CommandLine commandLine("Melaphyre-Runtime", "Runs a Melaphyre game: the exported game in <executable directory>/Game, or the project given with --project.");
		commandLine.AddOption("project", "PATH", "Run this project (its .mproj file or folder) instead of the exported game");
		commandLine.AddOption("scene", "PATH", "Start with this scene (for example Assets/Scenes/Level2.scene) instead of the project's start scene");
		commandLine.AddFlag("test", "Test run: a fixed frame time; the exit code is the number of failures (Application.Quit(failures), script faults, engine errors)");
		commandLine.AddOption("timeout-frames", "N", fmt::format("With --test: frames after which a run that has not quit counts one failure and ends (default {})", DefaultTimeoutFrames));
		commandLine.AddFlag("api-coverage", "Count Lua API use: every function or property no script used is a failure");
		commandLine.AddFlag("no-plugins", "Run without the game's C# plugins (machines without .NET)");
		commandLine.AddFlag("no-graphics", "Dedicated servers: no GPU device at all, even when the machine has one, and no rendering (implies --headless)");
		commandLine.AddOption("frame-rate", "N", fmt::format("Frames per second when no script sets Application.targetFrameRate: 0 = as fast as possible, at most {} (default: the project's Player.HeadlessFrameRate in headless runs, no cap in windowed runs and test runs)", MaxFrameRate));
		commandLine.AddFlag("server", "Start a dedicated server in every scene the run starts (port: --port, else the project's Network.Port; address: Network.BindAddress, 127.0.0.1 unless set to 0.0.0.0 for other machines)");
		commandLine.AddFlag("host", "Start a host (a server with this game as its own client) in every scene the run starts");
		commandLine.AddOption("connect", "ADDRESS[:PORT]", "Connect to a server when each scene starts (port: --port, else the project's Network.Port)");
		commandLine.AddOption("port", "N", "The port of --server or --host (0: any free port, logged) or of --connect");
		commandLine.AddFlag("quit-on-disconnect", "With --connect: end the run when the connection ends (exit code 0 when the server closed it, 1 otherwise)");
		commandLine.AddOption("lua-debug-port", "N", "Serve the Lua debugger's Debug Adapter Protocol on 127.0.0.1:N for VS Code or another client; 0 picks a free port, which the log's \"attach ... to 127.0.0.1:N\" line names (off by default: a client can run any Lua in the game)");
		commandLine.AddFlag("lua-debug-wait", "With --lua-debug-port: start the first scene once a debugger client has attached and set its breakpoints");
		commandLine.AddFlag("vk-validation", "Enable the Vulkan validation layers (on by default in Debug builds)");
		commandLine.AddFlag("demo-scene", "Show the renderer's built-in demo scene instead of a game");
		commandLine.AddOption("verify-report", "PATH", "When the run ends, write what it proved to PATH as JSON: build identity, game, start scene, frames, script faults, engine errors, validation messages");
		commandLine.AddOption("profile", "PATH", "Record a profiler capture of the game's first frames (--profile-frames) and write it to PATH: CPU scopes per thread, GPU passes and counters, for the editor's Profiler window (profiler.load)");
		commandLine.AddOption("profile-frames", "N", fmt::format("With --profile: the frames to capture (1 to {}, default {})", Profiler::MaxCaptureFrames, DefaultProfileFrames));
		commandLine.AddOption("profile-format", "FORMAT", "With --profile: capture (default; profiler.load reads it) or chrome (the Chrome trace event format, for chrome://tracing and ui.perfetto.dev)");
		commandLine.AddFlag("version", "Print the build identity as one line of JSON and exit");
		DeclareEngineCommandLineOptions(commandLine);
		if (std::optional<int> exitCode = ParseApplicationCommandLine(commandLine, args, specification))
			return { nullptr, *exitCode };
		if (commandLine.Has("version"))
		{
			// The executable's own output (the exporter compares it with the editor's identity).
			fmt::print("{}\n", FormatVersionLine("Melaphyre-Runtime"));
			std::fflush(stdout);
			return { nullptr, 0 };
		}

		EngineSpecification engine;
		if (Result<void> engineOptions = ReadEngineCommandLineOptions(commandLine, engine); engineOptions.IsError())
			return { nullptr, ReportUsageError(commandLine, engineOptions.GetError()) };

		RuntimeSpecification runtime;
		runtime.DemoScene = commandLine.Has("demo-scene");
		runtime.Test = commandLine.Has("test");
		runtime.ApiCoverage = commandLine.Has("api-coverage");
		if (runtime.DemoScene && (commandLine.Has("project") || commandLine.Has("scene") || runtime.Test || runtime.ApiCoverage))
			return { nullptr, ReportUsageError(commandLine, "--demo-scene runs no game: it cannot be combined with --project, --scene, --test or --api-coverage") };
		if (runtime.Test && commandLine.Has("frames"))
			return { nullptr, ReportUsageError(commandLine, "--test runs until the game calls Application.Quit: use --timeout-frames instead of --frames") };
		if (commandLine.Has("timeout-frames"))
		{
			if (!runtime.Test)
				return { nullptr, ReportUsageError(commandLine, "--timeout-frames needs --test") };
			Result<uint64_t> frames = CommandLine::ParseInteger<uint64_t>(*commandLine.GetValue("timeout-frames"));
			if (frames.IsError() || *frames == 0)
				return { nullptr, ReportUsageError(commandLine, fmt::format("Invalid value for --timeout-frames: {}", frames.IsError() ? frames.GetError() : "must be at least 1")) };
			runtime.TimeoutFrames = *frames;
		}
		else if (runtime.Test)
			runtime.TimeoutFrames = DefaultTimeoutFrames;
		if (std::optional<std::string> report = commandLine.GetValue("verify-report"))
		{
			if (runtime.DemoScene)
				return { nullptr, ReportUsageError(commandLine, "--verify-report reports on a game: it cannot be combined with --demo-scene") };
			if (report->empty())
				return { nullptr, ReportUsageError(commandLine, "Invalid value for --verify-report: the path is empty") };
			std::error_code error;
			runtime.VerifyReportFile = std::filesystem::absolute(FileSystem::FromUTF8(*report), error).lexically_normal();
			runtime.RequestedFrames = specification.FrameLimit.value_or(0);
		}
		if (Result<void> profile = ReadProfileOptions(commandLine, runtime); profile.IsError())
			return { nullptr, ReportUsageError(commandLine, profile.GetError()) };
		const bool noGraphics = commandLine.Has("no-graphics");
		if (noGraphics && (runtime.DemoScene || commandLine.Has("vk-validation")))
			return { nullptr, ReportUsageError(commandLine, "--no-graphics creates no GPU device: it cannot be combined with --demo-scene or --vk-validation") };
		if (std::optional<std::string> value = commandLine.GetValue("frame-rate"))
		{
			Result<uint32_t> rate = CommandLine::ParseInteger<uint32_t>(*value);
			if (rate.IsError() || *rate > MaxFrameRate)
				return { nullptr, ReportUsageError(commandLine, fmt::format("Invalid value for --frame-rate: {}", rate.IsError() ? rate.GetError() : fmt::format("must be 0 (no cap) to {} (got {})", MaxFrameRate, *rate))) };
			runtime.FrameRate = static_cast<int32_t>(*rate);
		}
		if (Result<void> network = ReadNetworkOptions(commandLine, runtime); network.IsError())
			return { nullptr, ReportUsageError(commandLine, network.GetError()) };
		if (std::optional<std::string> port = commandLine.GetValue("lua-debug-port"))
		{
			// 0: any free port (the attach line in the log names it).
			Result<uint16_t> value = ParsePort(*port, 0, "lua-debug-port");
			if (value.IsError())
				return { nullptr, ReportUsageError(commandLine, value.GetError()) };
			runtime.LuaDebugPort = *value;
		}
		runtime.LuaDebugWait = commandLine.Has("lua-debug-wait");
		if (runtime.LuaDebugWait && !runtime.LuaDebugPort)
			return { nullptr, ReportUsageError(commandLine, "--lua-debug-wait needs --lua-debug-port") };

		// A dedicated server has no window and no GPU device, whatever the machine has.
		if (noGraphics)
			specification.Headless = true;
		engine.Headless = specification.Headless;
		engine.Graphics = !noGraphics;
		// A window needs the GPU; headless runs (servers, tests, export verification) also work without one.
		engine.GraphicsRequired = !specification.Headless;
		if (commandLine.Has("vk-validation"))
			engine.GraphicsValidation = true;
		engine.Plugins = !commandLine.Has("no-plugins");

		if (!runtime.DemoScene)
		{
			Result<GameLocation> game = LocateGame(commandLine.GetValue("project"));
			if (game.IsError())
			{
				MP_CRITICAL("The game cannot start: {}", game.GetError());
				return { nullptr, 1 };
			}
			const Ref<Project>& project = game->GameProject;
			if (std::optional<std::string> scene = commandLine.GetValue("scene"))
			{
				Result<std::string> reference = ToSceneReference(*scene, *project);
				if (reference.IsError())
					return { nullptr, ReportUsageError(commandLine, reference.GetError()) };
				runtime.StartScene = *reference;
			}

			const ProjectSettings& settings = project->GetSettings();
			specification.Name = settings.Player.WindowTitle.empty() ? settings.Name : settings.Player.WindowTitle;
			specification.WindowWidth = settings.Player.Width;
			specification.WindowHeight = settings.Player.Height;
			specification.WindowResizable = settings.Player.Resizable;
			specification.WindowFullscreen = settings.Player.Fullscreen;
			engine.VSync = settings.Player.VSync;
			engine.Assets = game->Assets;
			// Headless runs (servers) would otherwise spin a core; test runs are as fast as possible.
			if (!runtime.FrameRate && specification.Headless && !runtime.Test)
				runtime.FrameRate = static_cast<int32_t>(settings.Player.HeadlessFrameRate);
			if (runtime.Test)
			{
				// One fixed step per frame: test runs repeat exactly, however fast the machine is.
				specification.FixedFrameTime = settings.Physics.FixedTimestep;
				runtime.RandomSeed = TestRandomSeed;
				runtime.PrefsFile = MakeTestFile(*project, "prefs.yaml");
				runtime.InputOverridesFile = MakeTestFile(*project, "input.yaml");
			}
			MP_INFO("Game '{}' ({})", settings.Name, project->GetProjectFile());
			Project::SetActive(project);
		}

		return { CreateScope<RuntimeApplication>(specification, engine, runtime), 0 };
	}

}

#include "Melaphyre/Core/EntryPoint.h"
