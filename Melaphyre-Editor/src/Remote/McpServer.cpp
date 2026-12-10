#include "McpServer.h"

#include "Commands/CommandRegistry.h"
#include "Commands/JsonSchema.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr std::string_view VersionKey = "io.modelcontextprotocol/protocolVersion";
		constexpr std::string_view CapabilitiesKey = "io.modelcontextprotocol/clientCapabilities";
		constexpr size_t MaxDescriptionLength = 1500;
		// Tools whose results can be large (Claude Code saves results over its default limit to a file).
		constexpr std::string_view LargeResultTools[] = { "scene_get", "entity_get", "editor_commands", "editor_describe", "component_list", "asset_list", "asset_read", "log_read", "lua_api", "view_screenshot" };

		Json ErrorResponse(const Json& id, int code, std::string message, Json data = nullptr)
		{
			Json error = Json::object();
			error["code"] = code;
			error["message"] = std::move(message);
			if (!data.is_null())
				error["data"] = std::move(data);
			return Json{ { "jsonrpc", "2.0" }, { "id", id }, { "error", std::move(error) } };
		}

		Json ResultResponse(const Json& id, Json result)
		{
			return Json{ { "jsonrpc", "2.0" }, { "id", id }, { "result", std::move(result) } };
		}

		bool AtLeast(std::string_view version, std::string_view minimum)
		{
			// Revisions are ISO dates, so text order is time order.
			return version >= minimum;
		}

		Json InlineSchema(const Json& schema)
		{
			Json inlined = SchemaValidator::InlineReferences(schema);
			inlined.erase("$defs");
			return inlined;
		}

		std::string ToolDescription(const CommandSpec& specification)
		{
			std::string text = specification.Summary;
			if (!specification.Description.empty())
				text += "\n\n" + specification.Description;
			if (text.size() > MaxDescriptionLength)
			{
				text.resize(MaxDescriptionLength - 3);
				// Do not cut a UTF-8 sequence in half.
				while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80)
					text.pop_back();
				if (!text.empty() && (static_cast<unsigned char>(text.back()) & 0x80) != 0)
					text.pop_back();
				text += "...";
			}
			return text;
		}

		Json Tool(std::string name, std::string title, std::string description, Json inputSchema, Json outputSchema, bool readOnly, bool destructive, bool idempotent, bool openWorld, std::string_view version)
		{
			Json tool = Json::object();
			tool["name"] = name;
			if (AtLeast(version, "2025-06-18"))
				tool["title"] = title;
			tool["description"] = std::move(description);
			tool["inputSchema"] = std::move(inputSchema);
			if (AtLeast(version, "2025-06-18") && !outputSchema.is_null())
				tool["outputSchema"] = std::move(outputSchema);
			if (AtLeast(version, "2025-03-26"))
				tool["annotations"] = Json{ { "title", title }, { "readOnlyHint", readOnly }, { "destructiveHint", destructive }, { "idempotentHint", idempotent }, { "openWorldHint", openWorld } };
			if (std::find(std::begin(LargeResultTools), std::end(LargeResultTools), name) != std::end(LargeResultTools))
				tool["_meta"] = Json{ { "anthropic/maxResultSizeChars", 200000 } };
			return tool;
		}

	}

	const std::vector<std::string>& McpServer::GetLegacyVersions()
	{
		static const std::vector<std::string> s_Versions = { "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };
		return s_Versions;
	}

	McpServer::McpServer(const CommandRegistry& catalog, IMcpBridge& bridge, std::string version)
		: m_Catalog(catalog), m_Bridge(bridge), m_Version(std::move(version))
	{
		for (const CommandSpec* specification : m_Catalog.GetCommands())
			m_ToolToCommand.emplace(ToolName(specification->Name), specification->Name);
	}

	std::string McpServer::ToolName(std::string_view command)
	{
		std::string name(command);
		std::replace(name.begin(), name.end(), '.', '_');
		return name;
	}

	std::string McpServer::GetInstructions()
	{
		return "Melaphyre game-engine editor. Every editor operation is a tool named family_action.\n"
			   "Start: project_open {path} or project_create {path, template}; then scene_get for the hierarchy and component_list for component fields. "
			   "References: entities by id string (from results), \"/Parent/Child\" path or unique name; assets by \"Assets/...\" path, \"Builtin/Cube\" or handle string. "
			   "Values: vectors [x,y,z], rotations Euler degrees [x,y,z], colors [r,g,b,a] or \"#RRGGBB\", enums by name, component fields in PascalCase. "
			   "Changes are undoable (editor_undo) and are NOT saved until scene_save.\n"
			   "Scripts: write Lua with asset_write, check with lua_check, attach with lua_attach; lua_api returns the scripting API. "
			   "Test deterministically: play_start {paused:true}, input_sequence or input_key, play_step / play_wait, then log_read (and view_screenshot when the renderer is available); play_stop discards play-mode changes.\n"
			   "Errors include a name and a hint: fix the arguments and retry. editor_call reaches plugin commands listed by editor_commands.";
	}

	Json McpServer::ServerInfo() const
	{
		return Json{ { "name", "melaphyre" }, { "title", "Melaphyre Editor" }, { "version", m_Version } };
	}

	Json McpServer::Complete(Json result, const std::string& version) const
	{
		if (version == LatestVersion)
		{
			result["resultType"] = "complete";
			result["_meta"] = Json{ { "io.modelcontextprotocol/serverInfo", Json{ { "name", "melaphyre" }, { "version", m_Version } } } };
		}
		return result;
	}

	std::optional<std::string> McpServer::HandleLine(std::string_view line)
	{
		JsonUtils::ParseFailure failure;
		Result<Json> parsed = JsonUtils::Parse(line, &failure);
		if (parsed.IsError())
			return JsonUtils::Dump(ErrorResponse(nullptr, -32700, fmt::format("Parse error: {}", failure.Message)));
		const Json& message = *parsed;
		if (message.is_array())
			return JsonUtils::Dump(ErrorResponse(nullptr, -32600, "Invalid request: batches are not supported"));
		if (!message.is_object())
			return JsonUtils::Dump(ErrorResponse(nullptr, -32600, "Invalid request: expected a JSON object"));

		const Json* idValue = JsonUtils::Find(message, "id");
		const Json* methodValue = JsonUtils::Find(message, "method");
		if (!methodValue)
			return std::nullopt; // a response to a request we never send
		if (!methodValue->is_string())
			return idValue ? std::optional<std::string>(JsonUtils::Dump(ErrorResponse(*idValue, -32600, "Invalid request: \"method\" must be a string"))) : std::nullopt;
		const std::string method = methodValue->get<std::string>();
		const Json* paramsValue = JsonUtils::Find(message, "params");
		const Json params = paramsValue && paramsValue->is_object() ? *paramsValue : Json::object();

		if (!idValue)
			return std::nullopt; // notifications (initialized, cancelled, progress) need no answer
		if (!idValue->is_string() && !idValue->is_number_integer())
			return JsonUtils::Dump(ErrorResponse(nullptr, -32600, "Invalid request: \"id\" must be a string or an integer"));
		const Json id = *idValue;

		if (method == "initialize")
		{
			const std::string requested = JsonUtils::GetString(params, "protocolVersion").value_or("");
			const std::vector<std::string>& legacy = GetLegacyVersions();
			const std::string version = std::find(legacy.begin(), legacy.end(), requested) != legacy.end() ? requested : legacy.front();
			m_SessionVersion = version;
			Json result = Json::object();
			result["protocolVersion"] = version;
			result["capabilities"] = Json{ { "tools", Json{ { "listChanged", false } } } };
			result["serverInfo"] = ServerInfo();
			result["instructions"] = GetInstructions();
			return JsonUtils::Dump(ResultResponse(id, std::move(result)));
		}

		std::string version;
		const Json* meta = JsonUtils::Find(params, "_meta");
		const Json* requested = meta ? JsonUtils::Find(*meta, VersionKey) : nullptr;
		if (requested)
		{
			if (!requested->is_string() || *requested != LatestVersion)
			{
				Json supported = Json::array({ std::string(LatestVersion) });
				for (const std::string& legacy : GetLegacyVersions())
					supported.push_back(legacy);
				return JsonUtils::Dump(ErrorResponse(id, -32022, "Unsupported protocol version", Json{ { "supported", std::move(supported) }, { "requested", *requested } }));
			}
			if (!JsonUtils::Find(*meta, CapabilitiesKey))
				return JsonUtils::Dump(ErrorResponse(id, -32602, fmt::format("Missing _meta.{}", CapabilitiesKey)));
			version = std::string(LatestVersion);
		}
		else if (m_SessionVersion)
			version = *m_SessionVersion;
		else if (method == "ping")
			version = GetLegacyVersions().front();
		else
			return JsonUtils::Dump(ErrorResponse(id, -32602, fmt::format("Missing _meta.{} (or call initialize first)", VersionKey)));

		return JsonUtils::Dump(HandleRequest(id, method, params, version));
	}

	Json McpServer::HandleRequest(const Json& id, const std::string& method, const Json& params, const std::string& version)
	{
		if (method == "ping")
			return ResultResponse(id, Json::object());
		if (method == "server/discover")
		{
			Json result = Json::object();
			result["supportedVersions"] = Json::array({ std::string(LatestVersion) });
			result["capabilities"] = Json{ { "tools", Json{ { "listChanged", false } } } };
			result["instructions"] = GetInstructions();
			result["ttlMs"] = 3600000;
			result["cacheScope"] = "public";
			return ResultResponse(id, Complete(std::move(result), version));
		}
		if (method == "tools/list")
		{
			Json result = Json{ { "tools", BuildTools(version) } };
			if (version == LatestVersion)
			{
				result["ttlMs"] = 300000;
				result["cacheScope"] = "public";
			}
			return ResultResponse(id, Complete(std::move(result), version));
		}
		if (method == "tools/call")
		{
			std::optional<CommandError> protocolError;
			Json result = CallTool(params, version, protocolError);
			if (protocolError)
				return ErrorResponse(id, static_cast<int>(protocolError->Code), protocolError->Message);
			return ResultResponse(id, Complete(std::move(result), version));
		}
		return ErrorResponse(id, -32601, fmt::format("Method not found: {}", method));
	}

	Json McpServer::BuildTools(std::string_view protocolVersion) const
	{
		Json tools = Json::array();
		for (const CommandSpec* specification : m_Catalog.GetCommands())
		{
			const std::string name = ToolName(specification->Name);
			if (name == "project_open" || name == "project_create")
				continue; // bridge-local versions below
			tools.push_back(Tool(name, specification->Title, ToolDescription(*specification), InlineSchema(specification->Params.ToJson()), InlineSchema(specification->Result.ToJson()),
				specification->HasFlag(CommandFlags::ReadOnly), specification->HasFlag(CommandFlags::Destructive), specification->HasFlag(CommandFlags::Idempotent),
				specification->HasFlag(CommandFlags::Network), protocolVersion));
		}

		const Json anyObject = Json{ { "type", "object" } };
		tools.push_back(Tool("editor_status", "Editor connection status", "Returns whether an editor is connected, its project, process id and mode, and whether this server started it. Never starts an editor.",
			Json{ { "type", "object" }, { "properties", Json::object() }, { "additionalProperties", false } }, anyObject, true, false, true, false, protocolVersion));
		tools.push_back(Tool("editor_call", "Call any command", "Runs any editor command by its dotted name, including plugin commands (plugin.<name>.<action>) listed by editor_commands. Prefer the dedicated tools.",
			Json{ { "type", "object" }, { "properties", Json{ { "method", Json{ { "type", "string" }, { "description", "Command name, e.g. \"entity.create\"." } } }, { "params", anyObject } } }, { "required", Json::array({ "method" }) }, { "additionalProperties", false } },
			anyObject, false, false, false, false, protocolVersion));
		const Json unsaved = Json{ { "type", "string" }, { "enum", Json::array({ "error", "save", "discard" }) }, { "default", "error" } };
		tools.push_back(Tool("project_open", "Open a project", "Opens a Melaphyre project (its folder or .mproj file) in the connected editor, or starts a headless editor on it. Relative paths are relative to the repository root. Returns project.info.",
			Json{ { "type", "object" },
				{ "properties", Json{ { "path", Json{ { "type", "string" }, { "minLength", 1 } } }, { "gui", Json{ { "type", "boolean" }, { "default", false }, { "description", "Start the windowed editor instead of a headless one." } } }, { "unsavedChanges", unsaved } } },
				{ "required", Json::array({ "path" }) },
				{ "additionalProperties", false } },
			anyObject, false, false, true, false, protocolVersion));
		tools.push_back(Tool("project_create", "Create a project", "Creates a project folder (template 3DStarter: a scene with camera, light and sky; 3DPlatformer: a small playable level; Empty: an empty scene) and opens it, starting a headless editor when none is connected. Relative paths are relative to the repository root.",
			Json{ { "type", "object" },
				{ "properties", Json{ { "path", Json{ { "type", "string" }, { "minLength", 1 } } }, { "name", Json{ { "type", "string" } } }, { "template", Json{ { "type", "string" }, { "enum", Json::array({ "3DStarter", "3DPlatformer", "Empty" }) }, { "default", "3DStarter" } } }, { "gui", Json{ { "type", "boolean" }, { "default", false } } } } },
				{ "required", Json::array({ "path" }) },
				{ "additionalProperties", false } },
			anyObject, false, false, false, false, protocolVersion));

		std::sort(tools.begin(), tools.end(), [](const Json& left, const Json& right) { return left["name"].get<std::string>() < right["name"].get<std::string>(); });
		return tools;
	}

	Json McpServer::CallTool(const Json& params, const std::string& version, std::optional<CommandError>& protocolError)
	{
		const std::optional<std::string> name = JsonUtils::GetString(params, "name");
		if (!name)
		{
			protocolError = CommandError::Make(ErrorCode::InvalidParams, "tools/call needs a tool name");
			return nullptr;
		}
		const Json* argumentsValue = JsonUtils::Find(params, "arguments");
		if (argumentsValue && !argumentsValue->is_object() && !argumentsValue->is_null())
		{
			protocolError = CommandError::Make(ErrorCode::InvalidParams, "tools/call arguments must be an object");
			return nullptr;
		}
		const Json arguments = argumentsValue && argumentsValue->is_object() ? *argumentsValue : Json::object();

		if (*name == "editor_status")
			return ToolResult(m_Bridge.GetStatus(), version);
		if (*name == "editor_call")
		{
			const std::optional<std::string> method = JsonUtils::GetString(arguments, "method");
			if (!method)
				return ToolResult(CommandError::Make(ErrorCode::InvalidParams, "editor_call needs \"method\" (a command name such as \"entity.create\")"), version);
			const Json* callParams = JsonUtils::Find(arguments, "params");
			return ToolResult(m_Bridge.CallEditor(*method, callParams && callParams->is_object() ? *callParams : Json::object()), version);
		}
		if (*name == "project_open")
			return ToolResult(m_Bridge.OpenProject(arguments), version);
		if (*name == "project_create")
			return ToolResult(m_Bridge.CreateProject(arguments), version);

		const auto command = m_ToolToCommand.find(*name);
		if (command == m_ToolToCommand.end())
		{
			protocolError = CommandError::Make(ErrorCode::InvalidParams, fmt::format("Unknown tool: {}", *name));
			return nullptr;
		}
		return ToolResult(m_Bridge.CallEditor(command->second, arguments), version);
	}

	Json McpServer::ToolResult(Expected<Json> result, const std::string& version) const
	{
		Json content = Json::array();
		if (!result)
		{
			content.push_back(Json{ { "type", "text" }, { "text", result.GetError().Describe() } });
			return Json{ { "content", std::move(content) }, { "isError", true } };
		}

		Json structured = result->is_object() ? std::move(*result) : Json{ { "value", std::move(*result) } };
		// Images become image content (shown to the model) instead of base64 text.
		const std::optional<std::string> mimeType = JsonUtils::GetString(structured, "mimeType");
		const std::optional<std::string> data = JsonUtils::GetString(structured, "data");
		if (mimeType && data && mimeType->starts_with("image/"))
		{
			content.push_back(Json{ { "type", "image" }, { "data", *data }, { "mimeType", *mimeType } });
			structured.erase("data");
		}
		content.push_back(Json{ { "type", "text" }, { "text", JsonUtils::Dump(structured) } });
		Json response = Json{ { "content", std::move(content) } };
		if (AtLeast(version, "2025-06-18"))
			response["structuredContent"] = std::move(structured);
		response["isError"] = false;
		return response;
	}

}
