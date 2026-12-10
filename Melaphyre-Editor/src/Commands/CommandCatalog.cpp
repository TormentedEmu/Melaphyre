#include "CommandCatalog.h"

#include "Commands/CommandRegistry.h"

#include "Melaphyre/Core/Version.h"

#include <spdlog/fmt/fmt.h>

#include <map>

namespace Melaphyre {

	namespace {

		std::string FormatLimit(const Json& value)
		{
			return JsonUtils::Dump(value);
		}

		std::string Range(const Json& schema, std::string_view minimumKey, std::string_view maximumKey)
		{
			const Json* minimum = JsonUtils::Find(schema, minimumKey);
			const Json* maximum = JsonUtils::Find(schema, maximumKey);
			if (!minimum && !maximum)
				return {};
			return fmt::format(" [{}..{}]", minimum ? FormatLimit(*minimum) : std::string(), maximum ? FormatLimit(*maximum) : std::string());
		}

		// Markdown table cells cannot contain raw '|' or newlines.
		std::string Cell(std::string_view text)
		{
			std::string cell;
			for (char character : text)
			{
				if (character == '|')
					cell += "\\|";
				else if (character == '\n')
					cell += ' ';
				else
					cell.push_back(character);
			}
			return cell;
		}

		void AppendParameterTable(std::string& out, const Json& schema)
		{
			const Json* properties = JsonUtils::Find(schema, "properties");
			if (!properties || properties->empty())
			{
				out += "Parameters: none.\n\n";
				return;
			}
			std::vector<std::string> required;
			if (const Json* list = JsonUtils::Find(schema, "required"))
			{
				for (const Json& name : *list)
					required.push_back(name.get<std::string>());
			}
			out += "| Parameter | Type | Required | Default | Description |\n|---|---|---|---|---|\n";
			for (const auto& [name, property] : properties->items())
			{
				const bool isRequired = std::find(required.begin(), required.end(), name) != required.end();
				const Json* defaultValue = JsonUtils::Find(property, "default");
				std::string description = JsonUtils::GetString(property, "description").value_or("");
				if (description.empty() && property.contains("$ref"))
				{
					const std::string reference = property["$ref"].get<std::string>();
					if (const Json* definition = SchemaDefinitions::Find(reference.substr(reference.rfind('/') + 1)))
						description = JsonUtils::GetString(*definition, "description").value_or("");
				}
				out += fmt::format("| `{}` | {} | {} | {} | {} |\n", name, Cell(CommandCatalog::DescribeType(property)), isRequired ? "yes" : "", defaultValue ? fmt::format("`{}`", Cell(JsonUtils::Dump(*defaultValue))) : std::string(), Cell(description));
			}
			out += "\n";
		}

	}

	std::string CommandCatalog::DescribeType(const Json& schema)
	{
		if (!schema.is_object())
			return "any";
		if (const Json* reference = JsonUtils::Find(schema, "$ref"); reference && reference->is_string())
		{
			const std::string& text = reference->get_ref<const std::string&>();
			return text.substr(text.rfind('/') + 1);
		}
		if (const Json* alternatives = JsonUtils::Find(schema, "anyOf"); alternatives && alternatives->is_array())
		{
			std::string text;
			for (const Json& alternative : *alternatives)
			{
				if (!text.empty())
					text += " | ";
				text += DescribeType(alternative);
			}
			return text;
		}
		if (const Json* values = JsonUtils::Find(schema, "enum"); values && values->is_array())
		{
			if (values->size() > 12)
				return fmt::format("string ({} names)", values->size());
			std::string text;
			for (const Json& value : *values)
			{
				if (!text.empty())
					text += " | ";
				text += JsonUtils::Dump(value);
			}
			return text;
		}

		std::string type;
		bool nullable = false;
		if (const Json* types = JsonUtils::Find(schema, "type"))
		{
			if (types->is_string())
				type = types->get<std::string>();
			else if (types->is_array())
			{
				for (const Json& candidate : *types)
				{
					if (candidate == "null")
						nullable = true;
					else
						type = candidate.get<std::string>();
				}
			}
		}

		std::string text;
		if (type == "array")
		{
			const Json* items = JsonUtils::Find(schema, "items");
			std::string element = items ? DescribeType(*items) : std::string("any");
			if (element.find(' ') != std::string::npos)
				element = "(" + element + ")";
			text = element + "[]" + Range(schema, "minItems", "maxItems");
		}
		else if (type == "object")
		{
			const Json* additional = JsonUtils::Find(schema, "additionalProperties");
			text = additional && additional->is_object() ? fmt::format("{{ <name>: {} }}", DescribeType(*additional)) : std::string("object");
		}
		else if (type == "string")
			text = "string" + Range(schema, "minLength", "maxLength");
		else if (type == "integer" || type == "number")
			text = type + Range(schema, "minimum", "maximum");
		else if (!type.empty())
			text = type;
		else
			text = "any";
		if (nullable)
			text += " | null";
		return text;
	}

	Json CommandCatalog::Summarize(const CommandSpec& specification, bool includeSchemas)
	{
		Json summary = Json::object();
		summary["name"] = specification.Name;
		summary["title"] = specification.Title;
		summary["summary"] = specification.Summary;
		summary["flags"] = specification.GetFlagNames();
		summary["playMode"] = std::string(PlayModePolicyName(specification.PlayMode));
		if (includeSchemas)
		{
			summary["params"] = specification.Params.ToJson();
			summary["result"] = specification.Result.ToJson();
		}
		return summary;
	}

	Json CommandCatalog::Describe(const CommandSpec& specification)
	{
		Json description = Summarize(specification, false);
		description["description"] = specification.Description;
		description["params"] = specification.Params.ToJson();
		description["result"] = specification.Result.ToJson();
		Json errors = Json::array();
		for (ErrorCode code : specification.Errors)
			errors.push_back(Json{ { "code", static_cast<int32_t>(code) }, { "name", std::string(ErrorCodeName(code)) } });
		description["errors"] = std::move(errors);
		Json examples = Json::array();
		for (const CommandExample& example : specification.Examples)
			examples.push_back(Json{ { "title", example.Title }, { "params", example.Params } });
		description["examples"] = std::move(examples);
		return description;
	}

	Json CommandCatalog::ToJson(const CommandRegistry& registry)
	{
		Json catalog = Json::object();
		catalog["fileVersion"] = 1;
		catalog["editorVersion"] = std::string(VersionString);
		catalog["protocolVersion"] = RemoteProtocolVersion;
		catalog["defs"] = SchemaDefinitions::GetAll();
		Json commands = Json::array();
		for (const CommandSpec* specification : registry.GetCommands())
			commands.push_back(Describe(*specification));
		catalog["commands"] = std::move(commands);
		return catalog;
	}

	std::string CommandCatalog::ToMarkdown(const CommandRegistry& registry)
	{
		std::map<std::string, std::vector<const CommandSpec*>> families;
		std::vector<std::string> familyOrder;
		for (const CommandSpec* specification : registry.GetCommands())
		{
			const std::string family(specification->GetFamily());
			if (!families.contains(family))
				familyOrder.push_back(family);
			families[family].push_back(specification);
		}

		std::string out;
		out += "# Editor commands\n\n";
		out += "<!-- Generated from the command registry; do not edit. Regenerate with:\n";
		out += "     Melaphyre-Editor --dump-commands-md Docs/EditorCommands.md -->\n\n";
		out += fmt::format("Every editor operation is a command (`family.action`) with a JSON Schema for its parameters and result. The same {} commands are reachable from the JSON-RPC server, `melaphyre call`, batch files (`--exec`, `melaphyre batch`, `editor.batch`) and the MCP server (tool name: `.` replaced by `_`, e.g. `entity_create`). Design: [Design/RemoteControl.md](Design/RemoteControl.md); how to drive the editor: the `editor-control` skill.\n\n", registry.GetCommands().size());
		out += "Conventions: ids and handles are decimal strings; vectors are arrays; rotations are Euler degrees; colors are `[r, g, b, a]` or `\"#RRGGBB\"`; enums are names; component fields keep their PascalCase names. Mutating commands in play mode act on the play-mode copy and return `\"transient\": true`. Errors carry `data.name` and usually `data.hint`.\n\n";
		out += "Parameter names: `path` is where something new is made or written (`material.create`, `asset.write`, `scene.save`, `prefab.create`); something that exists is referenced by a parameter named after its kind: `asset` (`asset.info`, `asset.read`, `asset.duplicate`), `material` (`material.set`, `material.assign`), `prefab`, `script`, `entity` or `entities`, `component`. `entity`, `entities` and `instance` (and `asset` and `assets`) may be used for one another where a command has only one of them. Where a command aims at either an entity or a place, `target` is an entity and `point` a world position (`entity.lookAt`).\n\n";
		out += "Flags: **undoable** (one undo entry, `editor.undo`), **readOnly**, **destructive**, **idempotent**, **requiresProject**, **network** (uses the internet), **nonTransactional** (switches project, scene or play state: not allowed inside an atomic `editor.batch`), **requiresViewport** (needs the scene renderer). Mode: **any**, **editOnly** (fails in play mode), **playOnly**.\n\n";

		out += "## Families\n\n| Family | Commands |\n|---|---|\n";
		for (const std::string& family : familyOrder)
		{
			std::string names;
			for (const CommandSpec* specification : families[family])
			{
				if (!names.empty())
					names += ", ";
				names += fmt::format("`{}`", specification->Name);
			}
			out += fmt::format("| [{}](#{}) | {} |\n", family, family, names);
		}
		out += "\n";

		for (const std::string& family : familyOrder)
		{
			out += fmt::format("## {}\n\n| Command | Summary | Flags | Mode |\n|---|---|---|---|\n", family);
			for (const CommandSpec* specification : families[family])
			{
				std::string flags;
				for (const std::string& flag : specification->GetFlagNames())
					flags += (flags.empty() ? "" : ", ") + flag;
				out += fmt::format("| `{}` | {} | {} | {} |\n", specification->Name, Cell(specification->Summary), flags, PlayModePolicyName(specification->PlayMode));
			}
			out += "\n";

			for (const CommandSpec* specification : families[family])
			{
				out += fmt::format("### {}\n\n**{}.** {}\n\n", specification->Name, specification->Title, specification->Summary);
				if (!specification->Description.empty())
					out += specification->Description + "\n\n";
				AppendParameterTable(out, specification->Params.ToJson());
				out += fmt::format("Result:\n\n```json\n{}\n```\n\n", JsonUtils::DumpPretty(specification->Result.ToJson()));
				if (!specification->Errors.empty())
				{
					std::string errors;
					for (ErrorCode code : specification->Errors)
						errors += fmt::format("{}`{}`", errors.empty() ? "" : ", ", ErrorCodeName(code));
					out += fmt::format("Errors: {} (and `InvalidParams`).\n\n", errors);
				}
				for (const CommandExample& example : specification->Examples)
					out += fmt::format("Example — {}:\n\n```json\n{}\n```\n\n", example.Title, JsonUtils::Dump(example.Params));
			}
		}

		out += "## Shared definitions\n\nParameters and results refer to these with `$ref` (`#/$defs/<Name>`); MCP tool schemas have them inlined.\n\n";
		const Json definitions = SchemaDefinitions::GetAll();
		for (const auto& [name, schema] : definitions.items())
			out += fmt::format("### {}\n\n```json\n{}\n```\n\n", name, JsonUtils::DumpPretty(schema));

		out += "## Error codes\n\n| Code | Name | Meaning |\n|---|---|---|\n";
		for (ErrorCode code : GetAllErrorCodes())
			out += fmt::format("| {} | `{}` | {} |\n", static_cast<int32_t>(code), ErrorCodeName(code), Cell(ErrorCodeDescription(code)));
		return out;
	}

}
