#pragma once

#include "Commands/CommandError.h"
#include "Commands/JsonSchema.h"

#include "Melaphyre/Core/Base.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// Version of the remote protocol (JSON-RPC methods, wire conventions); bumped on breaking changes.
	inline constexpr int RemoteProtocolVersion = 1;

	enum class CommandFlags : uint32_t
	{
		None = 0,
		Undoable = BIT(0),         // runs inside an undo transaction (one undo entry)
		ReadOnly = BIT(1),         // never changes the project, scene, assets or settings (MCP readOnlyHint)
		Destructive = BIT(2),      // may delete user data (MCP destructiveHint)
		Idempotent = BIT(3),       // repeating it with the same parameters changes nothing more (MCP idempotentHint)
		RequiresProject = BIT(4),  // fails with NoProject while no project is open
		Network = BIT(5),          // talks to the internet (MCP openWorldHint)
		// Switches the project, the scene or the play state (or quits): undo cannot span it, so it is
		// refused inside an atomic editor.batch.
		NonTransactional = BIT(6),
		RequiresViewport = BIT(7), // needs the viewport service (the scene renderer)
		// Runs while the game is stopped in the Lua debugger (Docs/Design/LuaDebugger.md §7.1): it never
		// runs game scripts or changes the playing scene. Read-only commands may run anyway.
		DebuggerSafe = BIT(8)
	};

	constexpr uint32_t operator|(CommandFlags left, CommandFlags right)
	{
		return static_cast<uint32_t>(left) | static_cast<uint32_t>(right);
	}

	constexpr uint32_t operator|(uint32_t left, CommandFlags right)
	{
		return left | static_cast<uint32_t>(right);
	}

	// When a command may run.
	enum class PlayModePolicy
	{
		Any = 0,
		EditOnly,
		PlayOnly
	};

	std::string_view PlayModePolicyName(PlayModePolicy policy);

	// Who started a command (logged, recorded in undo entries).
	enum class CommandSource
	{
		UI = 0,
		Remote,
		Batch,
		Plugin,
		Script,
		Test
	};

	std::string_view CommandSourceName(CommandSource source);

	// The answer of a command that completes after its handler returned (the debug.* commands that wait
	// for the game to stop, Docs/Design/LuaDebugger.md §7.2). A caller that can wait (the JSON-RPC
	// server) offers a slot in CommandOptions; a handler that defers puts an answer there and returns at
	// once (its return value is not sent); Complete() delivers the real answer later, on the main thread.
	class CommandAnswer
	{
	public:
		using Callback = std::function<void(const CommandResult& result)>;

		// The first call wins; later ones are ignored.
		void Complete(CommandResult result);
		bool IsComplete() const { return m_Result.has_value(); }
		const std::optional<CommandResult>& GetResult() const { return m_Result; }
		// Called once with the answer (at once when it is already complete); null to stop listening.
		void SetCallback(Callback callback);
	private:
		std::optional<CommandResult> m_Result;
		Callback m_Callback;
	};

	struct CommandOptions
	{
		CommandSource Source = CommandSource::UI;
		// Non-empty: coalesce with the open undo entry of the same key (continuous edits such as an
		// inspector drag, Docs/Design/Editor.md §6.4). Set by the UI only, never by remote calls.
		std::string MergeKey;
		// Replaces the command's title in the undo history.
		std::string UndoName;
		// Non-null: the caller can wait for a deferred answer (CommandAnswer).
		Ref<CommandAnswer>* DeferredAnswer = nullptr;
	};

	struct CommandExample
	{
		std::string Title;
		Json Params = Json::object();
	};

	// Everything known about a command except its handler: drives validation, the catalogue
	// (editor.commands, Docs/EditorCommands.md) and the MCP tool list.
	struct CommandSpec
	{
		std::string Name;        // "entity.create": family.action, action in lowerCamelCase
		std::string Title;       // "Create entity"
		std::string Summary;     // one line, starts with a verb
		std::string Description; // markdown; the critical facts first
		Schema Params = Schema::Object();
		Schema Result = Schema::Object().AnyProperties();
		uint32_t Flags = 0;
		PlayModePolicy PlayMode = PlayModePolicy::Any;
		std::vector<ErrorCode> Errors; // documented application errors (InvalidParams is implicit)
		std::vector<CommandExample> Examples;

		bool HasFlag(CommandFlags flag) const { return (Flags & static_cast<uint32_t>(flag)) != 0; }
		// "entity" for "entity.create".
		std::string_view GetFamily() const;
		// Flag names for the catalogue ("undoable", "readOnly", ...).
		std::vector<std::string> GetFlagNames() const;
	};

}
