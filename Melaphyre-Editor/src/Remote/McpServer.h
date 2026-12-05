#pragma once

#include "Commands/CommandError.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class CommandRegistry;

	// What the MCP server needs from the outside world: the editor (connected or launched on demand)
	// and the project tools that work without one. The CLI implements it; tests use a fake.
	class IMcpBridge
	{
	public:
		virtual ~IMcpBridge() = default;

		// Runs an editor command; the error of a failed command or of an unreachable editor.
		virtual Expected<Json> CallEditor(std::string_view method, const Json& params) = 0;
		// editor_status.
		virtual Json GetStatus() = 0;
		// project_open / project_create: work with or without a running editor.
		virtual Expected<Json> OpenProject(const Json& arguments) = 0;
		virtual Expected<Json> CreateProject(const Json& arguments) = 0;
	};

	// The Model Context Protocol server of `melaphyre mcp` (Docs/Design/RemoteControl.md §9): every
	// editor command is a tool (name: '.' replaced by '_'), plus editor_status, editor_call,
	// project_open and project_create. Speaks MCP 2026-07-28 (stateless: per-request _meta,
	// server/discover) and the initialize-based revisions 2025-11-25, 2025-06-18, 2025-03-26 and
	// 2024-11-05. Transport-independent: HandleLine() takes one message and returns the reply.
	class McpServer
	{
	public:
		static constexpr std::string_view LatestVersion = "2026-07-28";
		static const std::vector<std::string>& GetLegacyVersions();

		McpServer(const CommandRegistry& catalog, IMcpBridge& bridge, std::string version);

		// One incoming line -> the line to send back (nothing for notifications).
		std::optional<std::string> HandleLine(std::string_view line);
		// The tool definitions for a protocol version (sorted by name).
		Json BuildTools(std::string_view protocolVersion) const;
		static std::string GetInstructions();
		// "entity.create" -> "entity_create".
		static std::string ToolName(std::string_view command);
	private:
		Json HandleRequest(const Json& id, const std::string& method, const Json& params, const std::string& version);
		Json CallTool(const Json& params, const std::string& version, std::optional<CommandError>& protocolError);
		Json ToolResult(Expected<Json> result, const std::string& version) const;
		Json Complete(Json result, const std::string& version) const;
		Json ServerInfo() const;
	private:
		const CommandRegistry& m_Catalog;
		IMcpBridge& m_Bridge;
		std::string m_Version;
		std::optional<std::string> m_SessionVersion; // negotiated by initialize (legacy clients)
		std::unordered_map<std::string, std::string> m_ToolToCommand;
	};

}
