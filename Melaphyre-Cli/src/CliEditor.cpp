#include "CliEditor.h"

#include "Remote/CliMessages.h"

#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

#include <string>
#include <thread>

namespace Melaphyre::Cli {

	namespace {

		constexpr std::chrono::milliseconds PollInterval{ 50 };
		constexpr std::chrono::seconds ConnectTimeout{ 10 };
		constexpr std::string_view ClientName = "melaphyre-cli";

		bool HasProjectFile(const std::filesystem::path& directory)
		{
			std::error_code error;
			for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
			{
				std::error_code typeError;
				if (it->is_regular_file(typeError) && it->path().extension() == ".mproj")
					return true;
			}
			return false;
		}

		size_t CountProjectFiles(const std::filesystem::path& directory)
		{
			size_t count = 0;
			std::error_code error;
			for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
			{
				std::error_code typeError;
				if (it->is_regular_file(typeError) && it->path().extension() == ".mproj")
					count++;
			}
			return count;
		}

		CliFailure ConnectFailure(const std::string& error)
		{
			const bool authentication = error.find("authentication failed") != std::string::npos;
			return CliFailure{ authentication ? ExitCode::AuthenticationFailed : ExitCode::NoEditor, fmt::format("Cannot connect to the editor: {}", error) };
		}

		bool IsLockHeld(const std::filesystem::path& project)
		{
			const std::filesystem::path lockFile = SessionFile::GetLockPath(project);
			if (!FileSystem::Exists(lockFile))
				return false;
			Result<FileLock> lock = FileLock::TryAcquire(lockFile);
			return lock.IsError();
		}

	}

	std::optional<std::filesystem::path> FindProject(const std::filesystem::path& start)
	{
		if (std::optional<std::string> variable = Platform::GetEnv("MELAPHYRE_PROJECT"); variable && !variable->empty())
			return FileSystem::FromUTF8(*variable);
		std::error_code error;
		std::filesystem::path directory = std::filesystem::absolute(start, error);
		for (int depth = 0; depth < 64 && !directory.empty(); depth++)
		{
			if (CountProjectFiles(directory) == 1)
				return directory;
			const std::filesystem::path parent = directory.parent_path();
			if (parent == directory)
				break;
			directory = parent;
		}
		return std::nullopt;
	}

	std::variant<std::filesystem::path, CliFailure> ResolveProject(const std::filesystem::path& path)
	{
		std::error_code error;
		std::filesystem::path absolute = std::filesystem::absolute(path, error).lexically_normal();
		if (absolute.extension() == ".mproj")
			absolute = absolute.parent_path();
		if (!std::filesystem::is_directory(absolute, error) || !HasProjectFile(absolute))
			return CliFailure{ ExitCode::NoEditor, fmt::format("'{}' is not a Melaphyre project (no .mproj file)", FileSystem::ToUTF8(absolute)) };
		return absolute;
	}

	std::filesystem::path DefaultEditorExecutable()
	{
		if (std::optional<std::string> variable = Platform::GetEnv("MELAPHYRE_EDITOR"); variable && !variable->empty())
			return FileSystem::FromUTF8(*variable);
		Result<std::filesystem::path> directory = FileSystem::GetExecutableDirectory();
#if defined(MP_PLATFORM_WINDOWS)
		constexpr std::string_view Name = "Melaphyre-Editor.exe";
#else
		constexpr std::string_view Name = "Melaphyre-Editor";
#endif
		return directory.IsOk() ? *directory / Name : std::filesystem::path(Name);
	}

	std::variant<Connection, CliFailure> ConnectToEditor(const ConnectOptions& options)
	{
		if (options.Port)
		{
			Result<RpcClient> client = RpcClient::Connect(*options.Port, options.Token, ClientName, ConnectTimeout);
			if (client.IsError())
				return ConnectFailure(client.GetError());
			Connection connection;
			connection.Client = std::move(*client);
			connection.Session.Port = *options.Port;
			return connection;
		}

		const std::filesystem::path sessionFile = SessionFile::GetPath(options.Project);
		std::string staleReason;
		if (Result<EditorSession> session = SessionFile::Read(sessionFile); session.IsOk())
		{
			if (Process::IsProcessAlive(session->Pid))
			{
				Result<RpcClient> client = RpcClient::Connect(session->Port, session->Token, ClientName, ConnectTimeout);
				if (client.IsOk())
				{
					Connection connection;
					connection.Client = std::move(*client);
					connection.Session = *session;
					return connection;
				}
				staleReason = client.GetError();
			}
		}

		if (IsLockHeld(options.Project))
			return CliFailure{ ExitCode::NoEditor, fmt::format("An editor has the project open but does not answer{}{}", staleReason.empty() ? "" : ": ", staleReason) };
		if (!options.AllowStart)
			return CliFailure{ ExitCode::NoEditor, fmt::format("No editor is running for '{}'. Start one with: melaphyre start --project \"{}\"", FileSystem::ToUTF8(options.Project), FileSystem::ToUTF8(options.Project)) };
		return LaunchEditor(options, options.Project, { "--project", FileSystem::ToUTF8(options.Project) });
	}

	std::variant<Connection, CliFailure> LaunchEditor(const ConnectOptions& options, const std::filesystem::path& projectDirectory, std::vector<std::string> arguments)
	{
		const std::filesystem::path editor = options.Editor.empty() ? DefaultEditorExecutable() : options.Editor;
		if (!FileSystem::Exists(editor))
			return CliFailure{ ExitCode::NoEditor, fmt::format("The editor executable '{}' does not exist. Build it with: python Scripts/build.py (or pass --editor)", FileSystem::ToUTF8(editor)) };

		if (!options.Gui)
			arguments.insert(arguments.end(), { "--headless", "--serve", "--idle-timeout", std::to_string(CliMessages::HeadlessIdleTimeoutSeconds) });
		if (options.ParentPid)
			arguments.insert(arguments.end(), { "--parent-pid", std::to_string(*options.ParentPid) });
		arguments.insert(arguments.end(), options.ExtraEditorArguments.begin(), options.ExtraEditorArguments.end());

		// The log goes into the project; a project still to be created must stay empty until then.
		std::filesystem::path log;
		if (HasProjectFile(projectDirectory))
			log = projectDirectory / "Library" / "Logs" / "EditorHeadless.log";
		else if (Result<std::filesystem::path> logs = FileSystem::GetUserLogDirectory(); logs.IsOk())
			log = *logs / "EditorHeadless.log";
		if (!log.empty())
			static_cast<void>(FileSystem::CreateDirectories(log.parent_path()));

		ProcessSpawnOptions spawn;
		spawn.OutputFile = log;
		Result<ProcessID> pid = Process::Spawn(editor, arguments, spawn);
		if (pid.IsError())
			return CliFailure{ ExitCode::NoEditor, fmt::format("Cannot start the editor: {}", pid.GetError()) };

		const std::string logHint = log.empty() ? std::string() : fmt::format(" (see {})", FileSystem::ToUTF8(log));
		const auto deadline = std::chrono::steady_clock::now() + options.StartupTimeout;
		const std::filesystem::path sessionFile = SessionFile::GetPath(projectDirectory);
		for (;;)
		{
			// Ours, or another live editor: a second CLI that auto-started at the same moment may
			// have won the project lock (ours then exits with "locked"); use that one.
			const bool ourEditorAlive = Process::IsProcessAlive(*pid);
			Result<EditorSession> session = SessionFile::Read(sessionFile);
			if (session.IsOk() && (session->Pid == *pid || Process::IsProcessAlive(session->Pid)))
			{
				Result<RpcClient> client = RpcClient::Connect(session->Port, session->Token, ClientName, ConnectTimeout);
				if (client.IsOk())
				{
					Connection connection;
					connection.Client = std::move(*client);
					connection.Session = *session;
					connection.Started = session->Pid == *pid;
					return connection;
				}
			}
			// Ours is gone: wait on only while another editor holds the lock (it is starting up).
			if (!ourEditorAlive && !IsLockHeld(projectDirectory))
				return CliFailure{ ExitCode::NoEditor, fmt::format("The editor exited during startup{}", logHint) };
			if (std::chrono::steady_clock::now() >= deadline)
				return CliFailure{ ExitCode::Timeout, fmt::format("The editor did not start serving within {} s{}", options.StartupTimeout.count(), logHint) };
			std::this_thread::sleep_for(PollInterval);
		}
	}

}
