#include "CliMcpBridge.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::Cli {

	namespace {

		CommandError Unavailable(const CliFailure& failure)
		{
			return CommandError::Make(ErrorCode::Unsupported, failure.Message, "Check that the editor is built (python Scripts/build.py) and read Library/Logs/EditorHeadless.log of the project.");
		}

	}

	CliMcpBridge::CliMcpBridge(ConnectOptions options, std::filesystem::path root)
		: m_Options(std::move(options)), m_Root(std::move(root))
	{
	}

	std::filesystem::path CliMcpBridge::ResolvePath(const std::string& path) const
	{
		std::filesystem::path result = FileSystem::FromUTF8(path);
		if (!result.is_absolute())
			result = m_Root / result;
		return result.lexically_normal();
	}

	std::optional<CommandError> CliMcpBridge::Adopt(std::variant<Connection, CliFailure> result)
	{
		if (const CliFailure* failure = std::get_if<CliFailure>(&result))
			return Unavailable(*failure);
		Connection& connection = std::get<Connection>(result);
		m_LaunchedEditor = m_LaunchedEditor || connection.Started;
		m_Connection = std::move(connection);
		return std::nullopt;
	}

	std::optional<CommandError> CliMcpBridge::EnsureConnected()
	{
		if (m_Connection && m_Connection->Client.IsConnected())
			return std::nullopt;
		m_Connection.reset();
		if (m_Options.Project.empty())
			return CommandError::Make(ErrorCode::NoProject, "No project is open", "Call project_open {path} or project_create {path} first.");
		return Adopt(ConnectToEditor(m_Options));
	}

	Expected<Json> CliMcpBridge::Forward(std::string_view method, const Json& params)
	{
		if (std::optional<CommandError> failed = EnsureConnected())
			return *failed;
		RpcCallResult call = m_Connection->Client.Call(method, params, std::chrono::milliseconds(0));
		if (call.Failure != RpcFailure::None)
		{
			m_Connection.reset();
			return CommandError::Make(ErrorCode::Unsupported, fmt::format("Lost the connection to the editor: {}", call.Message), "Call the tool again to reconnect (a headless editor is started when needed).");
		}
		if (!call.Response.IsOk())
			return *call.Response.Error;
		return std::move(call.Response.Result);
	}

	Expected<Json> CliMcpBridge::CallEditor(std::string_view method, const Json& params)
	{
		return Forward(method, params);
	}

	Json CliMcpBridge::GetStatus()
	{
		Json status = Json::object();
		const bool connected = m_Connection && m_Connection->Client.IsConnected();
		status["connected"] = connected;
		status["project"] = m_Options.Project.empty() ? Json(nullptr) : Json(AssetPath::ToGenericUTF8(m_Options.Project));
		if (connected)
			status["editor"] = Json{ { "pid", m_Connection->Session.Pid }, { "port", m_Connection->Session.Port }, { "mode", m_Connection->Session.Mode } };
		else
			status["editor"] = nullptr;
		status["launchedByBridge"] = m_LaunchedEditor;
		return status;
	}

	Expected<Json> CliMcpBridge::OpenProject(const Json& arguments)
	{
		const std::optional<std::string> path = JsonUtils::GetString(arguments, "path");
		if (!path || path->empty())
			return CommandError::Make(ErrorCode::InvalidParams, "project_open needs \"path\"");
		const std::filesystem::path directory = ResolvePath(*path);
		const std::string unsaved = JsonUtils::GetString(arguments, "unsavedChanges").value_or("error");

		// The project folder (not a .mproj path): reconnecting later looks for its session file.
		std::variant<std::filesystem::path, CliFailure> project = ResolveProject(directory);
		if (const CliFailure* failure = std::get_if<CliFailure>(&project))
			return CommandError::Make(ErrorCode::NotFound, failure->Message, "Create one with project_create.").WithData("kind", "project").WithData("name", *path);
		const std::filesystem::path folder = std::get<std::filesystem::path>(project);

		if (m_Connection && m_Connection->Client.IsConnected())
		{
			Expected<Json> opened = Forward("project.open", Json{ { "path", FileSystem::ToUTF8(folder) }, { "unsavedChanges", unsaved } });
			if (opened)
				m_Options.Project = folder;
			return opened;
		}

		m_Options.Project = folder;
		m_Options.Gui = JsonUtils::GetBool(arguments, "gui").value_or(false);
		if (std::optional<CommandError> failed = EnsureConnected())
			return *failed;
		return Forward("project.info", Json::object());
	}

	Expected<Json> CliMcpBridge::CreateProject(const Json& arguments)
	{
		const std::optional<std::string> path = JsonUtils::GetString(arguments, "path");
		if (!path || path->empty())
			return CommandError::Make(ErrorCode::InvalidParams, "project_create needs \"path\"");
		const std::filesystem::path directory = ResolvePath(*path);
		const std::string projectTemplate = JsonUtils::GetString(arguments, "template").value_or("3DStarter");
		const std::optional<std::string> name = JsonUtils::GetString(arguments, "name");

		if (m_Connection && m_Connection->Client.IsConnected())
		{
			Json params = Json{ { "path", FileSystem::ToUTF8(directory) }, { "template", projectTemplate } };
			if (name)
				params["name"] = *name;
			Expected<Json> created = Forward("project.create", params);
			if (created)
				m_Options.Project = directory;
			return created;
		}

		std::vector<std::string> launch = { "--new-project", FileSystem::ToUTF8(directory), "--template", projectTemplate };
		if (name)
			launch.insert(launch.end(), { "--name", *name });
		m_Options.Gui = JsonUtils::GetBool(arguments, "gui").value_or(false);
		if (std::optional<CommandError> failed = Adopt(LaunchEditor(m_Options, directory, std::move(launch))))
			return *failed;
		m_Options.Project = directory;
		return Forward("project.info", Json::object());
	}

	void CliMcpBridge::Shutdown()
	{
		if (m_LaunchedEditor && m_Connection && m_Connection->Client.IsConnected())
			static_cast<void>(m_Connection->Client.Notify("editor.quit", Json{ { "force", true } }));
		m_Connection.reset();
	}

}
