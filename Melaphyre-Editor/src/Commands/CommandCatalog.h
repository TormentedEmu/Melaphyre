#pragma once

#include "Commands/CommandSpec.h"

#include <string>

namespace Melaphyre {

	class CommandRegistry;

	// The command catalogue as data: what editor.commands and editor.describe return, what the CLI
	// prints offline, what the MCP server turns into tools, and the generated Docs/EditorCommands.md.
	class CommandCatalog
	{
	public:
		// { name, title, summary, flags, playMode } (+ params and result schemas).
		static Json Summarize(const CommandSpec& specification, bool includeSchemas);
		// Everything: description, schemas, documented errors and examples.
		static Json Describe(const CommandSpec& specification);
		// { fileVersion, editorVersion, protocolVersion, defs, commands } for every command.
		static Json ToJson(const CommandRegistry& registry);
		// Docs/EditorCommands.md. Deterministic: depends on the registry only.
		static std::string ToMarkdown(const CommandRegistry& registry);
		// A compact type for documentation: "EntityRef", "integer [0..31]", "\"a\" | \"b\"", "Vec3[]".
		static std::string DescribeType(const Json& schema);
	};

}
