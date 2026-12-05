#include <doctest/doctest.h>

#include "Commands/Builtin/BuiltinCommands.h"
#include "Commands/CommandRegistry.h"
#include "Remote/McpServer.h"

#include <regex>

// The MCP server's protocol handling with a fake bridge (no editor, no process): both protocol eras,
// the tool list, tool results (text, structured, images, errors) and protocol errors.

using namespace Melaphyre;

namespace {

	class FakeBridge : public IMcpBridge
	{
	public:
		Expected<Json> CallEditor(std::string_view method, const Json& params) override
		{
			Calls.emplace_back(method, params);
			if (method == "entity.get")
				return CommandError::Make(ErrorCode::EntityNotFound, "Entity 'Plyer' not found", "Did you mean 'Player'?");
			if (method == "view.screenshot")
				return Json{ { "mimeType", "image/png" }, { "width", 2 }, { "height", 1 }, { "data", "iVBORw0KGgo=" } };
			return Json{ { "method", std::string(method) }, { "params", params } };
		}

		Json GetStatus() override { return Json{ { "connected", false } }; }
		Expected<Json> OpenProject(const Json& arguments) override { return Json{ { "opened", arguments.value("path", std::string()) } }; }
		Expected<Json> CreateProject(const Json& arguments) override { return Json{ { "created", arguments.value("path", std::string()) } }; }

		std::vector<std::pair<std::string, Json>> Calls;
	};

	CommandRegistry MakeCatalog()
	{
		CommandRegistry catalog;
		RegisterBuiltinCommands(catalog);
		return catalog;
	}

	struct McpHarness
	{
		CommandRegistry Catalog = MakeCatalog(); // registered before the server reads it
		FakeBridge Bridge;
		McpServer Server;

		McpHarness()
			: Server(Catalog, Bridge, "9.9.9")
		{
		}

		std::optional<Json> Send(const Json& message) { return SendLine(JsonUtils::Dump(message)); }

		std::optional<Json> SendLine(std::string_view line)
		{
			std::optional<std::string> reply = Server.HandleLine(line);
			if (!reply)
				return std::nullopt;
			CHECK(reply->find('\n') == std::string::npos);
			return Json::parse(*reply);
		}
	};

	Json Modern(Json params = Json::object())
	{
		params["_meta"] = Json{ { "io.modelcontextprotocol/protocolVersion", "2026-07-28" }, { "io.modelcontextprotocol/clientCapabilities", Json::object() } };
		return params;
	}

	Json Request(int id, std::string_view method, Json params = Json::object())
	{
		return Json{ { "jsonrpc", "2.0" }, { "id", id }, { "method", std::string(method) }, { "params", std::move(params) } };
	}

}

TEST_SUITE("Remote")
{
	TEST_CASE("Remote: MCP initialize negotiates a legacy protocol version")
	{
		McpHarness mcp;
		std::optional<Json> response = mcp.Send(Request(1, "initialize", Json{ { "protocolVersion", "2025-06-18" }, { "capabilities", Json::object() }, { "clientInfo", Json{ { "name", "test" } } } }));
		REQUIRE(response);
		CHECK((*response)["result"]["protocolVersion"] == "2025-06-18");
		CHECK((*response)["result"]["serverInfo"]["name"] == "melaphyre");
		CHECK((*response)["result"]["serverInfo"]["version"] == "9.9.9");
		CHECK((*response)["result"]["capabilities"]["tools"]["listChanged"] == false);
		CHECK((*response)["result"]["instructions"].get<std::string>().size() < 4096);
		CHECK_FALSE(mcp.Send(Json{ { "jsonrpc", "2.0" }, { "method", "notifications/initialized" } }).has_value());
		CHECK((*mcp.Send(Request(2, "ping")))["result"] == Json::object());

		// An unknown requested version gets the newest legacy one.
		McpHarness other;
		CHECK((*other.Send(Request(1, "initialize", Json{ { "protocolVersion", "1999-01-01" } })))["result"]["protocolVersion"] == "2025-11-25");
	}

	TEST_CASE("Remote: MCP 2026-07-28 is stateless: discover, version errors and missing metadata")
	{
		McpHarness mcp;
		Json response = *mcp.Send(Request(1, "server/discover", Modern()));
		CHECK(response["result"]["resultType"] == "complete");
		CHECK(response["result"]["supportedVersions"] == Json::array({ "2026-07-28" }));
		CHECK(response["result"]["ttlMs"] == 3600000);
		CHECK(response["result"]["cacheScope"] == "public");
		CHECK(response["result"]["_meta"]["io.modelcontextprotocol/serverInfo"]["name"] == "melaphyre");

		Json params = Modern();
		params["_meta"]["io.modelcontextprotocol/protocolVersion"] = "2030-01-01";
		response = *mcp.Send(Request(2, "tools/list", params));
		CHECK(response["error"]["code"] == -32022);
		CHECK(response["error"]["data"]["requested"] == "2030-01-01");
		CHECK(response["error"]["data"]["supported"][0] == "2026-07-28");

		params = Modern();
		params["_meta"].erase("io.modelcontextprotocol/clientCapabilities");
		CHECK((*mcp.Send(Request(3, "tools/list", params)))["error"]["code"] == -32602);
		CHECK((*mcp.Send(Request(4, "tools/list")))["error"]["code"] == -32602); // no _meta, no initialize
		CHECK((*mcp.Send(Request(5, "resources/list", Modern())))["error"]["code"] == -32601);
		CHECK((*mcp.SendLine("[1,2]"))["error"]["code"] == -32600);
		CHECK((*mcp.SendLine("{not json"))["error"]["code"] == -32700);
		// The server keeps going after every error.
		CHECK((*mcp.Send(Request(6, "server/discover", Modern())))["result"]["resultType"] == "complete");
	}

	TEST_CASE("Remote: MCP tools/list exposes every command as a tool with inlined schemas")
	{
		McpHarness mcp;
		const Json response = *mcp.Send(Request(1, "tools/list", Modern()));
		const Json& tools = response["result"]["tools"];
		CHECK(response["result"]["ttlMs"] == 300000);
		CHECK(tools.size() == mcp.Catalog.GetCommands().size() + 2); // + editor_status, editor_call (project_* replaced)

		const std::regex name(R"(^[A-Za-z0-9_.-]{1,128}$)");
		std::string previous;
		const Json* create = nullptr;
		for (const Json& tool : tools)
		{
			const std::string toolName = tool["name"].get<std::string>();
			INFO(toolName);
			CHECK(std::regex_match(toolName, name));
			CHECK(toolName > previous);
			previous = toolName;
			CHECK(tool["inputSchema"]["type"] == "object");
			CHECK(JsonUtils::Dump(tool["inputSchema"]).find("$ref") == std::string::npos);
			CHECK(tool.contains("title"));
			CHECK(tool.contains("annotations"));
			CHECK(tool["description"].get<std::string>().size() <= 1500);
			if (toolName == "entity_create")
				create = &tool;
		}
		REQUIRE(create);
		CHECK((*create)["inputSchema"]["properties"]["position"]["type"] == "array");
		CHECK((*create)["annotations"]["readOnlyHint"] == false);
		CHECK((*create)["outputSchema"]["type"] == "object");

		// Older clients get older tool fields.
		McpHarness old;
		old.Send(Request(1, "initialize", Json{ { "protocolVersion", "2024-11-05" } }));
		const Json oldTool = (*old.Send(Request(2, "tools/list")))["result"]["tools"][0];
		CHECK_FALSE(oldTool.contains("title"));
		CHECK_FALSE(oldTool.contains("outputSchema"));
		CHECK_FALSE(oldTool.contains("annotations"));
	}

	TEST_CASE("Remote: MCP tools/call forwards to the editor and maps results, images and errors")
	{
		McpHarness mcp;
		Json response = *mcp.Send(Request(1, "tools/call", Modern(Json{ { "name", "entity_create" }, { "arguments", Json{ { "name", "Player" } } } })));
		CHECK(response["result"]["isError"] == false);
		CHECK(response["result"]["resultType"] == "complete");
		CHECK(response["result"]["structuredContent"]["method"] == "entity.create");
		CHECK(response["result"]["content"][0]["type"] == "text");
		REQUIRE(mcp.Bridge.Calls.size() == 1);
		CHECK(mcp.Bridge.Calls[0].second["name"] == "Player");

		response = *mcp.Send(Request(2, "tools/call", Modern(Json{ { "name", "entity_get" }, { "arguments", Json{ { "entity", "Plyer" } } } })));
		CHECK(response["result"]["isError"] == true);
		CHECK(response["result"]["content"][0]["text"] == "EntityNotFound (1101): Entity 'Plyer' not found\nHint: Did you mean 'Player'?");
		CHECK_FALSE(response["result"].contains("structuredContent"));

		response = *mcp.Send(Request(3, "tools/call", Modern(Json{ { "name", "view_screenshot" } })));
		CHECK(response["result"]["content"][0] == Json{ { "type", "image" }, { "data", "iVBORw0KGgo=" }, { "mimeType", "image/png" } });
		CHECK_FALSE(response["result"]["structuredContent"].contains("data"));
		CHECK(response["result"]["structuredContent"]["width"] == 2);

		CHECK((*mcp.Send(Request(4, "tools/call", Modern(Json{ { "name", "no_such_tool" } }))))["error"]["code"] == -32602);
		CHECK((*mcp.Send(Request(5, "tools/call", Modern(Json{ { "name", "entity_create" }, { "arguments", 5 } }))))["error"]["code"] == -32602);

		// Bridge-local tools.
		CHECK((*mcp.Send(Request(6, "tools/call", Modern(Json{ { "name", "editor_status" } }))))["result"]["structuredContent"]["connected"] == false);
		CHECK((*mcp.Send(Request(7, "tools/call", Modern(Json{ { "name", "project_open" }, { "arguments", Json{ { "path", "Game" } } } }))))["result"]["structuredContent"]["opened"] == "Game");
		CHECK((*mcp.Send(Request(8, "tools/call", Modern(Json{ { "name", "project_create" }, { "arguments", Json{ { "path", "New" } } } }))))["result"]["structuredContent"]["created"] == "New");
		response = *mcp.Send(Request(9, "tools/call", Modern(Json{ { "name", "editor_call" }, { "arguments", Json{ { "method", "plugin.demo.run" }, { "params", Json{ { "x", 1 } } } } } })));
		CHECK(response["result"]["structuredContent"]["method"] == "plugin.demo.run");
		CHECK((*mcp.Send(Request(10, "tools/call", Modern(Json{ { "name", "editor_call" } }))))["result"]["isError"] == true);

		// Legacy clients before 2025-06-18 get no structured content.
		McpHarness old;
		old.Send(Request(1, "initialize", Json{ { "protocolVersion", "2025-03-26" } }));
		const Json oldResult = (*old.Send(Request(2, "tools/call", Json{ { "name", "editor_info" } })))["result"];
		CHECK_FALSE(oldResult.contains("structuredContent"));
		CHECK_FALSE(oldResult.contains("resultType"));
		CHECK(oldResult["content"][0]["type"] == "text");
	}
}
