#include "Commands/Builtin/BuiltinCommands.h"

#include "Export/GameExporter.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Project/Project.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// network.*: the play scene's multiplayer session for AI agents and tools (Docs/Design/Networking.md
// §8.3), and a second game process that joins it as a client.

namespace Melaphyre::BuiltinCommands {

	namespace {

		std::string PathText(const std::filesystem::path& path)
		{
			std::string text = FileSystem::ToUTF8(path);
			std::replace(text.begin(), text.end(), '\\', '/');
			return text;
		}

		// The play scene's network system; null (with the error) in edit mode or simulate mode.
		NetworkSystem* PlayNetwork(CommandContext& context, std::optional<CommandError>& error)
		{
			EditorContext& editor = context.GetEditor();
			NetworkSystem* network = editor.IsPlaying() ? NetworkSystem::Get(editor.GetActiveScene()) : nullptr;
			if (!network)
				error = CommandError::Make(ErrorCode::WrongPlayMode, "The network runs in Play mode", "Call play.start first (simulate mode has no network).");
			return network;
		}

		Json StatusResult(CommandContext& context)
		{
			EditorContext& editor = context.GetEditor();
			NetworkSystem* network = editor.IsPlaying() ? NetworkSystem::Get(editor.GetActiveScene()) : nullptr;
			Json result = Json::object();
			result["playing"] = network != nullptr;
			result["state"] = network ? std::string(network->GetStateName()) : std::string("Offline");
			result["port"] = network ? network->GetPort() : 0;
			result["tick"] = network ? network->GetTick() : 0;
			const std::optional<NetworkPeerId> local = network ? network->GetLocalPeer() : std::nullopt;
			result["localPeer"] = local ? Json(*local) : Json(nullptr);
			result["entities"] = network ? network->GetNetworkedEntityCount() : 0;
			Json peers = Json::array();
			if (network)
			{
				for (NetworkPeerId peer : network->GetPeers())
				{
					Json entry = Json{ { "peer", peer } };
					if (std::optional<NetworkPeerStats> stats = network->GetStats(peer))
					{
						entry["rtt"] = stats->RoundTripTime;
						entry["loss"] = JsonUtils::Number(stats->PacketLoss);
						entry["bytesSent"] = stats->BytesSent;
						entry["bytesReceived"] = stats->BytesReceived;
						entry["messagesSent"] = stats->MessagesSent;
						entry["messagesReceived"] = stats->MessagesReceived;
						entry["rejected"] = stats->Rejected;
					}
					peers.push_back(std::move(entry));
				}
			}
			result["peers"] = std::move(peers);
			const NetworkDisconnectReason last = network ? network->GetLastDisconnectReason() : NetworkDisconnectReason::None;
			result["lastDisconnect"] = last == NetworkDisconnectReason::None ? Json(nullptr) : Json(std::string(NetworkDisconnectReasonName(last)));
			return result;
		}

		Schema StatusSchema()
		{
			return Schema::Object()
				.Required("playing", Schema::Boolean().Description("Whether a play scene (with its network) exists."))
				.Required("state", Schema::Enum({ "Offline", "Connecting", "Client", "Server", "Host" }))
				.Required("port", Schema::Integer().Description("The port a server listens on or a client connects to; 0 offline."))
				.Required("tick", Schema::Integer())
				.Required("localPeer", Schema::Integer().Nullable().Description("0 on servers and hosts, the assigned peer ID on a connected client."))
				.Required("entities", Schema::Integer().Description("Networked entities (spawned and bound)."))
				.Required("peers", Schema::Array(Schema::Object().AnyProperties()).Description("Servers: the connected clients (0 first on a host); clients: the server once connected. Each: peer, rtt (ms), loss (0-1), bytesSent, bytesReceived, messagesSent, messagesReceived, rejected."))
				.Required("lastDisconnect", Schema::String().Nullable().Description("Why the last session of the play scene ended (\"ServerShutdown\", \"Timeout\", ...)."));
		}

		// An IPv4 address or a host name: letters, digits, dots and hyphens.
		bool IsHostName(std::string_view address)
		{
			return !address.empty() && std::all_of(address.begin(), address.end(), [](char character) {
				return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '.' || character == '-';
			});
		}

		// The editor's own build folder holds the game player.
		Result<std::filesystem::path> FindRuntime()
		{
			Result<std::filesystem::path> directory = FileSystem::GetExecutableDirectory();
			if (directory.IsError())
				return Error(directory.GetError());
			const std::filesystem::path runtime = *directory / GameExporter::GetRuntimeFileName();
			if (!FileSystem::Exists(runtime))
				return Error("'{}' does not exist (build Melaphyre-Runtime)", PathText(runtime));
			return runtime;
		}

	}

	void RegisterNetworkCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "network.status", "Network status")
			.Summary("Returns the play scene's network: its role, port, tick, peers with statistics and why its last session ended.")
			.Description("Works in every mode: outside Play mode the state is Offline. Statistics: rtt in milliseconds, loss of reliable packets (0-1), bytes and packets each way, and the messages a server dropped because the peer did not own their entity.")
			.Result(StatusSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Handler([](CommandContext& context, const Json&) -> CommandResult { return StatusResult(context); });

		CommandBuilder(registry, "network.start", "Start a server")
			.Summary("Starts a server (or a host: a server with the play scene as its own client) in the play scene.")
			.Description("Defaults come from the project's Network settings (`project.getSettings {\"section\": \"Network\"}`); port 0 picks a free port, returned in `port`. The default address, 127.0.0.1, keeps the session to this machine; 0.0.0.0 accepts other machines (the firewall may ask). The session ends with play mode; scripts get OnPeerConnected for each client (a host also for itself, peer 0).")
			.Params(Schema::Object()
					.Property("mode", Schema::Enum({ "server", "host" }).Default("host"))
					.Property("port", Schema::Integer().Range(0, 65535))
					.Property("maxClients", Schema::Integer().Range(1, NetworkSettings::MaxClientsLimit))
					.Property("address", Schema::String().MinLength(7).MaxLength(15).Description("The IPv4 address to listen on.")))
			.Result(StatusSchema())
			.Flags(CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::NetworkError })
			.Example("A host on this machine on a free port", Json{ { "mode", "host" }, { "port", 0 }, { "address", "127.0.0.1" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			std::optional<CommandError> error;
			NetworkSystem* network = PlayNetwork(context, error);
			if (!network)
				return *error;
			const NetworkSettings& settings = network->GetSettings();
			const uint16_t port = static_cast<uint16_t>(context.Has("port") ? context.GetInteger("port") : settings.Port);
			const uint32_t maxClients = static_cast<uint32_t>(context.Has("maxClients") ? context.GetInteger("maxClients") : settings.MaxClients);
			const std::string address = context.Has("address") ? context.GetString("address") : settings.BindAddress;
			Result<uint16_t> bound = network->StartServer(address, port, maxClients, context.GetString("mode") == "host");
			if (bound.IsError())
				return CommandError::Make(ErrorCode::NetworkError, bound.GetError());
			return StatusResult(context);
		});

		CommandBuilder(registry, "network.connect", "Connect to a server")
			.Summary("Connects the play scene to a server as a client (asynchronous: network.status shows Connecting, then Client).")
			.Params(Schema::Object()
					.Required("address", Schema::String().MinLength(1).MaxLength(253).Description("An IPv4 address or a host name."))
					.Property("port", Schema::Integer().Range(1, 65535).Description("Default: the project's Network.Port.")))
			.Result(StatusSchema())
			.Flags(CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::NetworkError })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			std::optional<CommandError> error;
			NetworkSystem* network = PlayNetwork(context, error);
			if (!network)
				return *error;
			const uint16_t port = static_cast<uint16_t>(context.Has("port") ? context.GetInteger("port") : network->GetSettings().Port);
			if (Result<void> connecting = network->Connect(context.GetString("address"), port); connecting.IsError())
				return CommandError::Make(ErrorCode::NetworkError, connecting.GetError());
			return StatusResult(context);
		});

		CommandBuilder(registry, "network.disconnect", "End the session")
			.Summary("Ends the play scene's session at once (a server's clients get ServerShutdown).")
			.Result(StatusSchema())
			.Flags(CommandFlags::RequiresProject | CommandFlags::Idempotent)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			std::optional<CommandError> error;
			NetworkSystem* network = PlayNetwork(context, error);
			if (!network)
				return *error;
			network->Disconnect();
			return StatusResult(context);
		});

		CommandBuilder(registry, "network.launchClient", "Launch a client process")
			.Summary("Starts a second, headless game process (Melaphyre-Runtime --no-graphics) that joins a server as a client.")
			.Description("The process runs this project from its sources with `--connect <address>:<port> --quit-on-disconnect --no-plugins` (C# plugins are not built a second time), so it ends when the server stops (play.stop) or after `frames` frames. Default address 127.0.0.1; default port: the play scene's server, else the project's Network.Port; default scene: the open scene when it is saved, else the start scene. Its log is `logFile` (Library/Logs/NetworkClient-<editor process>-<n>.log); `network.status` lists it among the peers once it joined.")
			.Params(Schema::Object()
					.Property("address", Schema::String().MinLength(1).MaxLength(253))
					.Property("port", Schema::Integer().Range(1, 65535))
					.Property("scene", Schema::String().MinLength(1).MaxLength(1024).Description("A scene path inside the project."))
					.Property("frames", Schema::Integer().Range(1, 100'000'000).Description("End after this many frames (60 per second).")))
			.Result(Schema::Object()
					.Required("pid", Schema::Integer())
					.Required("logFile", Schema::String())
					.Required("arguments", Schema::Array(Schema::String())))
			.Flags(CommandFlags::RequiresProject)
			.Errors({ ErrorCode::NotFound, ErrorCode::IoError })
			.Example("A client for the server of the play scene", Json::object())
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			const Ref<Project>& project = editor.GetProject();
			Result<std::filesystem::path> runtime = FindRuntime();
			if (runtime.IsError())
				return CommandError::Make(ErrorCode::NotFound, runtime.GetError(), "Build it: python Scripts/build.py --target Melaphyre-Runtime");
			NetworkSystem* network = editor.IsPlaying() ? NetworkSystem::Get(editor.GetActiveScene()) : nullptr;
			uint16_t port = static_cast<uint16_t>(project->GetSettings().Network.Port);
			if (context.Has("port"))
				port = static_cast<uint16_t>(context.GetInteger("port"));
			else if (network && network->IsServer())
				port = network->GetPort();
			if (port == 0)
				return CommandError::Make(ErrorCode::InvalidParams, "There is no port to connect to: the project's Network.Port is 0 and the play scene runs no server", "Start a server first (network.start) or pass port.");
			const std::string address = context.Has("address") ? context.GetString("address") : std::string("127.0.0.1");
			// The client gets "<address>:<port>": a colon in the address (a port, IPv6) would split it wrongly.
			if (!IsHostName(address))
				return CommandError::Make(ErrorCode::InvalidParams, fmt::format("'{}' is not an IPv4 address or host name", address), "Pass the port as port, not in the address.");
			std::vector<std::string> arguments = { "--project", PathText(project->GetProjectFile()), "--no-graphics", "--no-plugins", "--quit-on-disconnect", "--connect", fmt::format("{}:{}", address, port) };
			const std::string scene = context.Has("scene") ? context.GetString("scene") : editor.GetScenePath();
			if (!scene.empty())
			{
				arguments.push_back("--scene");
				arguments.push_back(scene);
			}
			if (context.Has("frames"))
			{
				arguments.push_back("--frames");
				arguments.push_back(std::to_string(context.GetInteger("frames")));
			}
			const std::filesystem::path logs = project->GetLibraryDirectory() / "Logs";
			if (Result<void> created = FileSystem::CreateDirectories(logs); created.IsError())
				return CommandError::Make(ErrorCode::IoError, created.GetError());
			// Named after this editor process and a count of its launches: the client's own process ID is only
			// known once it runs.
			static uint32_t s_LaunchCount = 0;
			const std::filesystem::path logFile = logs / FileSystem::FromUTF8(fmt::format("NetworkClient-{}-{}.log", Process::GetCurrentProcessID(), ++s_LaunchCount));
			arguments.push_back("--log-file");
			arguments.push_back(PathText(logFile));
			Result<ProcessID> process = Process::Spawn(*runtime, arguments, project->GetProjectDirectory());
			if (process.IsError())
				return CommandError::Make(ErrorCode::IoError, fmt::format("'{}' could not be started: {}", PathText(*runtime), process.GetError()));
			MP_INFO("Started a network client (process {}): {} {}", static_cast<uint64_t>(*process), PathText(*runtime), fmt::join(arguments, " "));
			return Json{ { "pid", static_cast<uint64_t>(*process) }, { "logFile", PathText(logFile) }, { "arguments", arguments } };
		});
	}

}
