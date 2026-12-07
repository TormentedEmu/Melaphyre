#include "EditorRemote.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Version.h"
#include "Melaphyre/Project/Project.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	namespace {

		std::filesystem::path Canonical(const std::filesystem::path& path)
		{
			std::error_code error;
			std::filesystem::path canonical = std::filesystem::weakly_canonical(path, error);
			return error ? path.lexically_normal() : canonical;
		}

		// A method name as the status bar lists it: clients choose the names, so they are cut (at a
		// UTF-8 character boundary) instead of being kept at any length.
		std::string ShortenMethodName(const std::string& method)
		{
			if (method.size() <= EditorRemote::MaxRecentCommandLength)
				return method;
			size_t length = EditorRemote::MaxRecentCommandLength;
			while (length > 0 && (static_cast<unsigned char>(method[length]) & 0xC0) == 0x80)
				length--;
			return method.substr(0, length);
		}

	}

	EditorRemote::EditorRemote(CommandRegistry& registry, EditorContext& editor)
		: m_Registry(registry), m_Editor(editor)
	{
		LuaDebugger::Get().AddListener(this);
	}

	EditorRemote::~EditorRemote()
	{
		LuaDebugger::Get().RemoveListener(this);
		Stop();
	}

	void EditorRemote::OnDebugStopped(const LuaStopInfo& stop)
	{
		// The requests that ran the game into the stop are answered now; their own results are dropped.
		m_Server.AnswerInFlight(CommandError::Make(ErrorCode::DebuggerStopped, fmt::format("The game stopped in the Lua debugger during this command: {}", stop.Description),
			"Inspect it with debug.stackTrace, debug.variables and debug.evaluate, then continue with debug.continue (add \"wait\" to run until the next stop). The command ends early once the game continues.")
				.WithData("stop", stop.Description)
				.WithData("script", stop.Path)
				.WithData("line", stop.Line));
	}

	Expected<FileLock> EditorRemote::LockProject(const std::filesystem::path& projectDirectory)
	{
		if (Result<void> library = FileSystem::CreateDirectories(projectDirectory / "Library"); library.IsError())
			return CommandError::Make(ErrorCode::IoError, library.GetError());
		Result<FileLock> lock = FileLock::TryAcquire(SessionFile::GetLockPath(projectDirectory));
		if (lock.IsOk())
			return std::move(*lock);

		std::string owner;
		if (Result<EditorSession> session = SessionFile::Read(SessionFile::GetPath(projectDirectory)); session.IsOk())
			owner = fmt::format(" (pid {})", session->Pid);
		return CommandError::Make(ErrorCode::Locked, fmt::format("The project is open in another editor{}", owner), "Use that editor (melaphyre connects to it through Library/EditorSession.json), or quit it first.")
			.WithData("detail", lock.GetError());
	}

	std::optional<CommandError> EditorRemote::Start(const EditorRemoteSpecification& specification, FileLock lock)
	{
		m_Specification = specification;
		if (m_Editor.HasProject())
		{
			m_BoundProject = Canonical(m_Editor.GetProjectDirectory());
			if (lock.IsHeld())
				m_Lock = std::move(lock);
			else
			{
				Expected<FileLock> acquired = LockProject(m_BoundProject);
				if (!acquired)
					return acquired.GetError();
				m_Lock = std::move(*acquired);
			}
		}
		// Later project switches take the new project's lock before the project opens.
		m_Editor.SetProjectGuard([this](const std::filesystem::path& directory) -> std::optional<CommandError> {
			const std::filesystem::path target = Canonical(directory);
			if (target == m_BoundProject && m_Lock.IsHeld())
				return std::nullopt;
			Expected<FileLock> acquired = LockProject(target);
			if (!acquired)
				return acquired.GetError();
			// The new session file first: if it cannot be written, the old project keeps its lock
			// and session file and the switch is refused.
			FileLock previousLock = std::move(m_Lock);
			const std::filesystem::path previousProject = std::exchange(m_BoundProject, target);
			const std::filesystem::path previousSession = std::exchange(m_SessionFile, std::filesystem::path());
			m_Lock = std::move(*acquired);
			if (std::optional<CommandError> failed = BindProject())
			{
				m_Lock = std::move(previousLock); // releases the new project's lock
				m_BoundProject = previousProject;
				m_SessionFile = previousSession;
				return failed;
			}
			if (!previousSession.empty())
			{
				std::error_code error;
				std::filesystem::remove(previousSession, error);
			}
			previousLock.Release();
			return std::nullopt;
		});

		if (!specification.Serve)
			return std::nullopt;

		Result<std::string> token = SessionFile::GenerateToken();
		if (token.IsError())
			return CommandError::Make(ErrorCode::InternalError, fmt::format("Cannot create a session token: {}", token.GetError()));
		m_Token = std::move(*token);
		m_StartedAt = FormatUtcTimestamp();

		RpcServerSpecification server;
		server.Port = specification.Port;
		server.Token = m_Token;
		server.MaxMessageBytes = specification.MaxMessageBytes;
		server.AuthenticateResult = MakeAuthenticateResult();
		if (Result<void> started = m_Server.Start(server); started.IsError())
			return CommandError::Make(ErrorCode::IoError, fmt::format("The remote-control server cannot listen: {}", started.GetError()));
		MP_INFO("Remote control listening on 127.0.0.1:{}", m_Server.GetPort());
		return BindProject();
	}

	std::optional<CommandError> EditorRemote::BindProject()
	{
		if (!m_Server.IsRunning() || m_BoundProject.empty())
			return std::nullopt;
		EditorSession session;
		session.ProtocolVersion = RemoteProtocolVersion;
		session.Pid = Process::GetCurrentProcessID();
		session.Port = m_Server.GetPort();
		session.Token = m_Token;
		session.Mode = m_Specification.Mode;
		session.Project = AssetPath::ToGenericUTF8(m_BoundProject);
		session.EditorVersion = std::string(VersionString);
		session.StartedAt = m_StartedAt;
		m_SessionFile = SessionFile::GetPath(m_BoundProject);
		if (Result<void> written = SessionFile::Write(m_SessionFile, session); written.IsError())
			return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot write the session file: {}", written.GetError()));
		return std::nullopt;
	}

	void EditorRemote::ReleaseProject()
	{
		if (!m_SessionFile.empty())
		{
			std::error_code error;
			std::filesystem::remove(m_SessionFile, error);
			m_SessionFile.clear();
		}
		m_Lock.Release();
		m_BoundProject.clear();
	}

	void EditorRemote::Stop()
	{
		m_Editor.SetProjectGuard(nullptr);
		m_Server.Stop();
		ReleaseProject();
	}

	Json EditorRemote::MakeAuthenticateResult() const
	{
		Json result = Json::object();
		result["protocolVersion"] = RemoteProtocolVersion;
		result["editorVersion"] = std::string(VersionString);
		result["mode"] = m_Specification.Mode;
		result["pid"] = Process::GetCurrentProcessID();
		return result;
	}

	void EditorRemote::Pump(std::chrono::milliseconds budget)
	{
		if (!m_Server.IsRunning())
			return;
		auto execute = [this](const RpcRequest& request, Ref<CommandAnswer>* deferred) -> CommandResult {
			if (m_Paused && request.Method != "editor.info")
				return CommandError::Make(ErrorCode::Busy, "Remote control is paused by the user", "Ask the person at the editor to resume remote control (status bar).").WithData("reason", "Remote control paused by the user");
			m_RecentCommands.push_back(ShortenMethodName(request.Method));
			while (m_RecentCommands.size() > MaxRecentCommands)
				m_RecentCommands.pop_front();
			m_CommandCount++;
			CommandOptions options;
			options.Source = CommandSource::Remote;
			options.DeferredAnswer = deferred;
			return m_Registry.Execute(request.Method, request.Params, options);
		};
		m_Server.Pump(execute, budget);
	}

}
