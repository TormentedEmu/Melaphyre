#pragma once

#include "CliEditor.h"

#include "Remote/McpServer.h"

#include <filesystem>
#include <optional>

namespace Melaphyre::Cli {

	// The MCP server's view of the editor (`melaphyre mcp`): one connection to the editor of the bound
	// project, started headless on first use (it exits with this process). project_open and
	// project_create bind a project, starting an editor when none is connected.
	class CliMcpBridge : public IMcpBridge
	{
	public:
		// `root` resolves relative project paths (the repository root from .mcp.json).
		CliMcpBridge(ConnectOptions options, std::filesystem::path root);

		Expected<Json> CallEditor(std::string_view method, const Json& params) override;
		Json GetStatus() override;
		Expected<Json> OpenProject(const Json& arguments) override;
		Expected<Json> CreateProject(const Json& arguments) override;

		// stdin closed: a started editor is told to quit (its unsaved work goes to recovery files).
		void Shutdown();
	private:
		std::optional<CommandError> EnsureConnected();
		Expected<Json> Forward(std::string_view method, const Json& params);
		std::filesystem::path ResolvePath(const std::string& path) const;
		std::optional<CommandError> Adopt(std::variant<Connection, CliFailure> result);
	private:
		ConnectOptions m_Options;
		std::filesystem::path m_Root;
		std::optional<Connection> m_Connection;
		bool m_LaunchedEditor = false;
	};

}
