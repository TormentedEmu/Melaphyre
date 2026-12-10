#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Commands/Builtin/BuiltinCommands.h"
#include "Commands/CommandCatalog.h"
#include "Commands/CommandContext.h"
#include "Commands/JsonSchema.h"
#include "Remote/McpServer.h"

#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"

#include <regex>
#include <set>

// The command layer's building blocks: JSON helpers, the schema builder and validator, the registry's
// dispatch rules, and the catalogue (every built-in command, the generated Docs/EditorCommands.md).

using namespace Melaphyre;

namespace {

	const std::filesystem::path CommandsDocument = std::filesystem::path(MP_SOURCE_DIR) / "Docs" / "EditorCommands.md";

	std::string NormalizeNewlines(std::string text)
	{
		std::erase(text, '\r');
		return text;
	}

	CommandRegistry& Catalog()
	{
		static CommandRegistry s_Registry = [] {
			CommandRegistry registry;
			RegisterBuiltinCommands(registry);
			return registry;
		}();
		return s_Registry;
	}

	bool HasMessage(const std::vector<SchemaViolation>& violations, std::string_view pointer, std::string_view part)
	{
		for (const SchemaViolation& violation : violations)
		{
			if (violation.Pointer == pointer && violation.Message.find(part) != std::string::npos)
				return true;
		}
		return false;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: entity, entities and instance (asset and assets) stand for one another where a command has one of them")
	{
		Tests::EditorFixture fixture;
		const std::string crate = fixture.CreateEntity(Json::parse(R"({"name":"Crate","preset":"Cube"})"));
		// A command that takes a list, given one; and one that takes one, given a list of one.
		fixture.Call("component.add", Json{ { "entity", "Crate" }, { "component", "Rigidbody" } });
		CHECK(fixture.Component("Crate", "Rigidbody")["Mass"] == 1);
		CHECK(fixture.Call("component.get", Json{ { "entities", Json::array({ "Crate" }) }, { "component", "Rigidbody" } })["values"]["Mass"] == 1);
		fixture.Call("prefab.create", Json{ { "entities", Json::array({ "Crate" }) }, { "path", "Assets/Crate" } });
		CHECK(fixture.Call("prefab.info", Json{ { "instance", "Crate" } })["modified"] == false);
		fixture.Call("prefab.apply", Json{ { "entity", "Crate" } });
		fixture.Call("asset.reimport", Json{ { "asset", "Assets/Crate.prefab" } });
		CHECK(fixture.Call("asset.info", Json{ { "assets", Json::array({ "Assets/Crate.prefab" }) } })["type"] == "Prefab");

		// Not when it would not be clear: several for one, or both names.
		fixture.CreateEntity(Json{ { "name", "Other" } });
		fixture.Fail("component.get", Json{ { "entities", Json::array({ "Crate", "Other" }) }, { "component", "Rigidbody" } }, ErrorCode::InvalidParams);
		fixture.Fail("component.add", Json{ { "entity", "Crate" }, { "entities", Json::array({ "Other" }) }, { "component", "Light" } }, ErrorCode::InvalidParams);
		const CommandError unknown = fixture.Fail("component.get", Json{ { "enttiy", "Crate" }, { "component", "Rigidbody" } }, ErrorCode::InvalidParams);
		CHECK(unknown.Message.find("entity") != std::string::npos);
	}

	TEST_CASE("Editor: JSON helpers parse with depth limits and dump invalid UTF-8 safely")
	{
		CHECK(JsonUtils::Parse("{\"a\": [1, 2, {\"b\": null}]}").IsOk());
		JsonUtils::ParseFailure failure;
		CHECK(JsonUtils::Parse("{\"a\": ", &failure).IsError());
		CHECK(failure.Byte > 0);
		CHECK(JsonUtils::Parse("[1, 2,]").IsError()); // trailing commas are not JSON

		const std::string deep = std::string(65, '[') + std::string(65, ']');
		CHECK(JsonUtils::ExceedsDepth(deep, 64));
		CHECK_FALSE(JsonUtils::ExceedsDepth(std::string(64, '[') + std::string(64, ']'), 64));
		CHECK_FALSE(JsonUtils::ExceedsDepth("\"[[[[[[[[[[[[[\\\"[[[[\"", 3)); // brackets inside strings do not count
		CHECK(JsonUtils::Parse(deep).IsError());

		Json text = std::string("bad \xC3\x28 byte");
		const std::string dumped = JsonUtils::Dump(text);
		CHECK(dumped.find('\n') == std::string::npos);
		CHECK(dumped.find("\xEF\xBF\xBD") != std::string::npos); // U+FFFD

		// Floats print with their shortest text, doubles stay exact.
		CHECK(JsonUtils::Dump(JsonUtils::Number(0.1f)) == "0.1");
		CHECK(JsonUtils::Dump(JsonUtils::Number(1.0 / 3.0)) == "0.3333333333333333");
		CHECK(JsonUtils::Number(std::nan("")).is_null());
	}

	TEST_CASE("Editor: JSON merge patches, base64 and suggestions")
	{
		Json target = Json::parse(R"({"a":1,"b":{"c":2,"d":3},"e":[1]})");
		JsonUtils::MergePatch(target, Json::parse(R"({"a":null,"b":{"c":5},"e":[2,3],"f":true})"));
		CHECK(target == Json::parse(R"({"b":{"c":5,"d":3},"e":[2,3],"f":true})"));

		for (std::string_view text : { "", "f", "fo", "foo", "foob", "fooba", "foobar" })
		{
			const std::string encoded = Base64::Encode(text);
			Result<std::vector<uint8_t>> decoded = Base64::Decode(encoded);
			REQUIRE(decoded.IsOk());
			CHECK(std::string(decoded->begin(), decoded->end()) == text);
		}
		CHECK(Base64::Encode("foobar") == "Zm9vYmFy");
		CHECK(Base64::Decode("Zm9v!mFy").IsError());
		CHECK(Base64::Decode("Zm9").IsError());
		CHECK(Base64::Decode("Z=9v").IsError());

		CHECK(Suggestions::Distance("Intensity", "Intensty") == 1);
		CHECK(Suggestions::Distance("ab", "ba") == 1); // a transposition
		const std::vector<std::string> names = { "Intensity", "Color", "Range", "Type" };
		CHECK(Suggestions::Find("intensty", names) == std::vector<std::string>{ "Intensity" });
		CHECK(Suggestions::Find("zzzzz", names).empty());
		CHECK(Suggestions::Join({ "a", "b", "c" }) == "'a', 'b' or 'c'");
	}

	TEST_CASE("Editor: the schema validator reports every violation with a pointer")
	{
		BuiltinCommands::RegisterSchemaDefinitions();
		const Schema schema = Schema::Object()
								  .Required("name", Schema::String().MinLength(1).MaxLength(5))
								  .Property("count", Schema::Integer().Range(0, 10))
								  .Property("ratio", Schema::Number().Minimum(0.5))
								  .Property("mode", Schema::Enum({ "fast", "slow" }))
								  .Property("tags", Schema::Array(Schema::String()).MinItems(1).MaxItems(2))
								  .Property("position", Schema::Ref("Vec3"))
								  .Property("parent", Schema::Ref("EntityRef").Nullable())
								  .Property("values", Schema::Map(Schema::Integer()))
								  .Property("color", Schema::Ref("Color"));

		CHECK(SchemaValidator::Validate(schema.ToJson(), Json::parse(R"({"name":"ok","count":3,"ratio":0.5,"mode":"fast","tags":["x"],"position":[1,2,3],"parent":null,"values":{"a":1},"color":"#FF0000"})")).empty());
		CHECK(SchemaValidator::Validate(schema.ToJson(), Json::parse(R"({"name":"ok","count":3.0,"color":[1,0,0,1]})")).empty()); // 3.0 is an integer

		const std::vector<SchemaViolation> violations = SchemaValidator::Validate(schema.ToJson(),
			Json::parse(R"({"count":11,"ratio":0.1,"mode":"fsat","tags":[],"position":[1,"x",3],"values":{"a":"b"},"color":true,"extra":1,"nmae":2})"));
		CHECK(HasMessage(violations, "", "missing required property 'name'"));
		CHECK(HasMessage(violations, "/count", "above the maximum 10"));
		CHECK(HasMessage(violations, "/ratio", "below the minimum 0.5"));
		CHECK(HasMessage(violations, "/mode", "did you mean 'fast'"));
		CHECK(HasMessage(violations, "/tags", "at least 1 item"));
		CHECK(HasMessage(violations, "/position/1", "expected number, got string"));
		CHECK(HasMessage(violations, "/values/a", "expected integer, got string"));
		CHECK(HasMessage(violations, "/color", "does not match any allowed form"));
		CHECK(HasMessage(violations, "/extra", "unknown property 'extra'"));
		CHECK(HasMessage(violations, "/nmae", "did you mean 'name'"));
		CHECK(HasMessage(SchemaValidator::Validate(schema.ToJson(), Json{ { "name", "toolong" } }), "/name", "at most 5 characters"));
		CHECK(HasMessage(SchemaValidator::Validate(schema.ToJson(), Json{ { "name", "" } }), "/name", "must not be empty"));
		CHECK(SchemaValidator::Validate(schema.ToJson(), Json{ { "name", "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9" } }).empty()); // 5 characters, 10 bytes

		// References are inlined for clients that do not resolve them, keeping local annotations.
		const Json inlined = SchemaValidator::InlineReferences(Schema::Object().Property("p", Schema::Ref("Vec3").Description("Where.")).ToJson());
		CHECK(inlined["properties"]["p"]["type"] == "array");
		CHECK(inlined["properties"]["p"]["description"] == "Where.");
		CHECK(inlined.dump().find("$ref") == std::string::npos);
	}

	TEST_CASE("Editor: the registry rejects unknown commands, bad parameters and wrong states with hints")
	{
		Tests::EditorFixture fixture(false);
		const CommandError unknown = fixture.Fail("entity.creat", Json::object(), ErrorCode::MethodNotFound);
		CHECK(unknown.Data["suggestions"].size() > 0);
		CHECK(unknown.Data["suggestions"][0] == "entity.create");
		CHECK(fixture.Fail("entity_create", Json::object(), ErrorCode::MethodNotFound).Data["suggestions"][0] == "entity.create");

		CHECK(fixture.Fail("entity.create", Json::array({ 1 }), ErrorCode::InvalidParams).Message.find("must be a JSON object") != std::string::npos);
		const CommandError invalid = fixture.Fail("entity.create", Json{ { "nmae", "x" }, { "position", Json::array({ 1, 2 }) } }, ErrorCode::InvalidParams);
		CHECK(invalid.Data["errors"].size() == 2);
		CHECK(invalid.Message.find("did you mean 'name'") != std::string::npos);
		CHECK(JsonUtils::GetString(invalid.Data, "hint")->find("editor.describe") != std::string::npos);

		// Project commands need a project; play commands need play mode.
		CHECK(JsonUtils::GetString(fixture.Fail("asset.list", Json::object(), ErrorCode::NoProject).Data, "hint")->find("project.create") != std::string::npos);
		const CommandError wrongMode = fixture.Fail("play.stop", Json::object(), ErrorCode::WrongPlayMode);
		CHECK(wrongMode.Data["state"] == "edit");

		// Commands that switch the project, scene or play state cannot run inside an atomic batch.
		const CommandError atomic = fixture.Fail("editor.batch", Json::parse(R"({"steps":[{"method":"entity.create"},{"method":"play.start"}]})"), ErrorCode::NotAllowed);
		CHECK(atomic.Data["failedStep"] == 1);
		CHECK(fixture.GetEditor().GetEditScene().GetEntityCount() == 0); // rolled back
	}

	TEST_CASE("Editor: a handler's exception becomes an InternalError, and results must be objects")
	{
		Tests::EditorFixture fixture(false);
		BuiltinCommands::CommandBuilder(fixture.GetRegistry(), "test.throws", "Throws").Summary("Throws.").Handler([](CommandContext&, const Json&) -> CommandResult {
			return Json::object().at("missing"); // nlohmann throws out_of_range
		});
		BuiltinCommands::CommandBuilder(fixture.GetRegistry(), "test.array", "Array").Summary("Returns an array.").Handler([](CommandContext&, const Json&) -> CommandResult { return Json::array(); });
		CHECK(fixture.Fail("test.throws", Json::object(), ErrorCode::InternalError).Message.find("failed unexpectedly") != std::string::npos);
		fixture.Fail("test.array", Json::object(), ErrorCode::InternalError);
		CHECK(fixture.GetRegistry().Unregister("test.throws"));
		CHECK_FALSE(fixture.GetRegistry().Unregister("test.throws"));
		CHECK(CommandRegistry::IsValidName("entity.setParent"));
		CHECK(CommandRegistry::IsValidName("plugin.myPlugin.doThing"));
		CHECK_FALSE(CommandRegistry::IsValidName("Entity.create"));
		CHECK_FALSE(CommandRegistry::IsValidName("entity"));
		CHECK_FALSE(CommandRegistry::IsValidName("entity.set_parent"));
		CHECK_FALSE(CommandRegistry::IsValidName("a.b.c"));
	}

	TEST_CASE("Editor: every built-in command has a valid specification")
	{
		const std::regex name(R"(^[a-z][a-zA-Z0-9]*\.[a-z][a-zA-Z0-9]*$)");
		const std::regex property(R"(^[A-Za-z0-9_.-]{1,64}$)");
		std::set<std::string> tools;
		CHECK(Catalog().GetCommands().size() >= 90);
		for (const CommandSpec* specification : Catalog().GetCommands())
		{
			INFO(specification->Name);
			CHECK(std::regex_match(specification->Name, name));
			CHECK_FALSE(specification->Title.empty());
			CHECK_FALSE(specification->Summary.empty());
			CHECK(specification->Summary.size() <= 200);
			CHECK(specification->Summary.back() == '.');
			CHECK(specification->Description.size() <= 1500);
			CHECK(specification->Params.ToJson()["type"] == "object");
			CHECK(specification->Result.ToJson()["type"] == "object");
			CHECK(SchemaValidator::CheckSubset(specification->Params.ToJson()).empty());
			CHECK(SchemaValidator::CheckSubset(specification->Result.ToJson()).empty());
			CHECK_FALSE((specification->HasFlag(CommandFlags::ReadOnly) && specification->HasFlag(CommandFlags::Undoable)));
			for (ErrorCode code : specification->Errors)
				CHECK(ErrorCodeName(code) != "Unknown");

			// The MCP tool: a unique name within Claude Code's limits, simple property names, no root
			// combinators, examples that validate.
			const std::string tool = McpServer::ToolName(specification->Name);
			CHECK(tools.insert(tool).second);
			CHECK(("mcp__melaphyre__" + tool).size() <= 128);
			const Json input = SchemaValidator::InlineReferences(specification->Params.ToJson());
			CHECK_FALSE(input.contains("anyOf"));
			if (input.contains("properties"))
			{
				for (const auto& [key, value] : input["properties"].items())
					CHECK(std::regex_match(key, property));
			}
			for (const CommandExample& example : specification->Examples)
			{
				INFO(example.Title);
				CHECK(SchemaValidator::Validate(specification->Params.ToJson(), example.Params).empty());
			}
		}
	}

	TEST_CASE("Editor: Docs/EditorCommands.md is generated from the registry and up to date")
	{
		Result<std::string> committed = FileSystem::ReadText(CommandsDocument);
		REQUIRE_MESSAGE(committed.IsOk(), CommandsDocument.string(), " is missing; generate it with: Melaphyre-Editor --dump-commands-md Docs/EditorCommands.md");
		CHECK_MESSAGE(NormalizeNewlines(*committed) == CommandCatalog::ToMarkdown(Catalog()),
			CommandsDocument.string(), " is out of date; regenerate it with: Melaphyre-Editor --dump-commands-md Docs/EditorCommands.md (or Melaphyre-Tests --no-skip --test-case=\"Editor: write Docs/EditorCommands.md\")");

		// Every command and every error code is documented.
		const std::string markdown = CommandCatalog::ToMarkdown(Catalog());
		for (const CommandSpec* specification : Catalog().GetCommands())
			CHECK(markdown.find("### " + specification->Name + "\n") != std::string::npos);
		for (ErrorCode code : GetAllErrorCodes())
			CHECK(markdown.find(std::string("`") + std::string(ErrorCodeName(code)) + "`") != std::string::npos);
	}

	TEST_CASE("Editor: write Docs/EditorCommands.md" * doctest::skip())
	{
		REQUIRE(FileSystem::WriteTextAtomic(CommandsDocument, CommandCatalog::ToMarkdown(Catalog())).IsOk());
	}

	TEST_CASE("Editor: editor.commands, editor.describe and editor.info describe the editor")
	{
		Tests::EditorFixture fixture(false);
		const Json all = fixture.Call("editor.commands");
		CHECK(all["commands"].size() == fixture.GetRegistry().GetCommands().size());
		const Json entity = fixture.Call("editor.commands", Json{ { "family", "entity" }, { "includeSchemas", true } });
		CHECK(entity["commands"].size() >= 10);
		CHECK(entity["commands"][0].contains("params"));
		CHECK(entity.contains("defs"));
		fixture.Fail("editor.commands", Json{ { "family", "entitty" } }, ErrorCode::NotFound);

		const Json described = fixture.Call("editor.describe", Json{ { "name", "entity_create" } });
		CHECK(described["name"] == "entity.create");
		CHECK(described["examples"].size() >= 1);
		CHECK(described["defs"].contains("EntityRef"));
		CHECK(fixture.Fail("editor.describe", Json{ { "name", "entity.creat" } }, ErrorCode::NotFound).Data["suggestions"][0] == "entity.create");

		const Json info = fixture.Call("editor.info");
		CHECK(info["mode"] == "headless");
		CHECK(info["project"].is_null());
		CHECK(info["playState"]["state"] == "edit");
		CHECK(info["viewport"]["available"] == false);
		CHECK(info["protocolVersion"] == RemoteProtocolVersion);
	}
}
