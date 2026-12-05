#pragma once

#include "Melaphyre/Core/Result.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// The outcome of running a plugin handler.
	struct PluginCallResult
	{
		bool Succeeded = false;
		nlohmann::json Value;      // the handler's result (null when it returned nothing)
		std::string Error;         // why it failed (unknown name, invalid arguments, the exception's message)
		std::string ExceptionType; // the managed exception's type when the handler threw ("InvalidOperationException")

		static PluginCallResult Success(nlohmann::json value);
		static PluginCallResult Failure(std::string error, std::string exceptionType = {});
	};

	// Runs a handler with its arguments as JSON text: an object for editor commands, an array for script
	// functions.
	using PluginHandler = std::function<PluginCallResult(std::string_view argumentsJson)>;

	enum class PluginEntryKind : uint8_t
	{
		EditorCommand = 0,
		ScriptFunction
	};

	// A command or function contributed by a plugin.
	struct PluginRegistryEntry
	{
		PluginEntryKind Kind = PluginEntryKind::EditorCommand;
		// The unique key: "plugin.<plugin>.<action>" for editor commands (the command layer's naming,
		// Docs/Design/RemoteControl.md §2.3), the registered name for script functions ("MyPlugin.Score").
		std::string Name;
		std::string LocalName; // as the plugin registered it ("bake", "MyPlugin.Score")
		std::string Description;
		// JSON Schema of an editor command's parameters object ({"type": "object"} when the plugin gave
		// none); null for script functions.
		nlohmann::json ParameterSchema;
		int32_t PluginID = 0;
		std::string PluginName;
		PluginHandler Handler;
	};

	// Editor commands and Lua-callable functions registered by plugins (Docs/Design/CSharpPlugins.md §6).
	// The plugin manager fills it while plugins load and empties a plugin's entries when it unloads; the
	// command layer lists and invokes the editor commands, Lua's Plugins.Call the script functions. Main
	// thread only.
	class PluginRegistry
	{
	public:
		// Editor command actions: a lowercase letter, then letters and digits ("bake", "spawnWave"), at
		// most 64 characters.
		static Result<void> ValidateCommandAction(std::string_view action);
		// Script function names: identifiers separated by dots ("MyPlugin.Score"), at most 128 characters.
		static Result<void> ValidateFunctionName(std::string_view name);
		// The plugin segment of command names: the plugin's letters and digits with a lowercase first
		// letter ("MyPlugin" -> "myPlugin", "my-tools" -> "mytools"); "plugin" when nothing is left.
		static std::string ToCommandSegment(std::string_view pluginName);
		// Parses a parameter schema: a JSON object whose "type", when present, is "object". Empty text is
		// {"type": "object"}.
		static Result<nlohmann::json> ParseParameterSchema(std::string_view schemaJson);

		Result<void> RegisterEditorCommand(std::string_view action, std::string description, std::string_view parameterSchemaJson, int32_t pluginId, std::string pluginName, PluginHandler handler);
		Result<void> RegisterScriptFunction(std::string_view name, std::string description, int32_t pluginId, std::string pluginName, PluginHandler handler);
		// Removes every entry of the plugin and returns how many there were.
		size_t UnregisterPlugin(int32_t pluginId);
		void Clear();

		const PluginRegistryEntry* FindEditorCommand(std::string_view name) const;
		const PluginRegistryEntry* FindScriptFunction(std::string_view name) const;
		// Sorted by name.
		std::vector<const PluginRegistryEntry*> GetEditorCommands() const;
		std::vector<const PluginRegistryEntry*> GetScriptFunctions() const;

		// Runs an editor command with its parameters object (null counts as {}).
		PluginCallResult InvokeEditorCommand(std::string_view name, const nlohmann::json& parameters) const;
		// Runs a script function with an array of arguments.
		PluginCallResult InvokeScriptFunction(std::string_view name, const nlohmann::json& arguments) const;

		// Increases whenever an entry is added or removed, so views of the registry know when to refresh.
		uint64_t GetRevision() const { return m_Revision; }
	private:
		const PluginRegistryEntry* Find(PluginEntryKind kind, std::string_view name) const;
		std::vector<const PluginRegistryEntry*> GetAll(PluginEntryKind kind) const;
		PluginCallResult Invoke(PluginEntryKind kind, std::string_view name, const nlohmann::json& arguments) const;
	private:
		std::vector<PluginRegistryEntry> m_Entries;
		uint64_t m_Revision = 0;
	};

}
