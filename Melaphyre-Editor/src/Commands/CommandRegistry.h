#pragma once

#include "Commands/CommandSpec.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class CommandContext;
	class EditorContext;

	using CommandHandler = std::function<CommandResult(CommandContext& context, const Json& params)>;

	// The one entry point for every editor operation (Docs/Design/Editor.md §5): the UI, the JSON-RPC
	// server, batch files, the MCP bridge, plugins and the tests all call Execute(). Execution
	// validates the parameters against the command's schema, checks the project and play-mode
	// preconditions, runs undoable commands inside an undo transaction (rolled back on failure), and
	// logs remote calls. Main thread only.
	class CommandRegistry
	{
	public:
		// Without an editor the registry is a catalogue only (the CLI): Execute() fails.
		explicit CommandRegistry(EditorContext* editor = nullptr);

		// Asserts on invalid or duplicate names and malformed specifications (programmer errors).
		void Register(CommandSpec specification, CommandHandler handler);
		bool Unregister(std::string_view name);
		const CommandSpec* Find(std::string_view name) const;
		// Every command, sorted by name.
		std::vector<const CommandSpec*> GetCommands() const;
		uint64_t GetVersion() const { return m_Version; }

		CommandResult Execute(std::string_view name, const Json& params, const CommandOptions& options = {});

		EditorContext* GetEditor() const { return m_Editor; }
		// Close command names for "did you mean".
		std::vector<std::string> SuggestNames(std::string_view name) const;
		// Valid command names: family.action (lowerCamelCase segments), or plugin.<plugin>.<action>.
		static bool IsValidName(std::string_view name);
		// The InvalidParams error Execute() gives for parameters that do not match the command's schema
		// (data.errors lists each violation); nullopt when they match. For tools that act on a command
		// without an editor (the CLI's project.create).
		static std::optional<CommandError> ValidateParams(const CommandSpec& specification, const Json& params);
	private:
		struct Entry
		{
			CommandSpec Specification;
			CommandHandler Handler;
		};

		const Entry* FindEntry(std::string_view name) const;
		CommandResult Run(const Entry& entry, const Json& params, const CommandOptions& options);
	private:
		EditorContext* m_Editor = nullptr;
		std::vector<Entry> m_Entries; // sorted by name
		uint64_t m_Version = 0;
		uint32_t m_Depth = 0; // nested Execute() calls (editor.batch steps)
	};

}
