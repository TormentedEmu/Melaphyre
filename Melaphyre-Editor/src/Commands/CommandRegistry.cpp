#include "CommandRegistry.h"

#include "Commands/CommandContext.h"
#include "Editor/EditorContext.h"

#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <algorithm>

namespace Melaphyre {

	namespace {

		// What a command acts on is called `entity`, `entities` or `instance`, and `asset` or `assets`,
		// whichever reads best for it; who calls several of them in a row mixes them up. Parameters with one of
		// those names that the command does not have, given where it has another, renamed (and one reference
		// put into a list, or taken out of a list of one); nullopt when there is nothing to rename.
		std::optional<Json> AdaptReferenceNames(const Json& schema, const Json& params)
		{
			static const std::vector<std::vector<std::string>> s_Synonyms = { { "entity", "entities", "instance" }, { "asset", "assets" } };
			const auto properties = schema.find("properties");
			if (properties == schema.end())
				return std::nullopt;
			std::optional<Json> adapted;
			for (const std::vector<std::string>& names : s_Synonyms)
			{
				std::vector<std::string> given;
				std::vector<std::string> wanted;
				bool complete = false; // one of the command's own names is given
				for (const std::string& name : names)
				{
					const bool known = properties->contains(name);
					if (params.contains(name))
					{
						complete = complete || known;
						if (!known)
							given.push_back(name);
					}
					else if (known)
						wanted.push_back(name);
				}
				if (complete || given.size() != 1 || wanted.size() != 1)
					continue;
				Json value = params[given.front()];
				const Json& property = (*properties)[wanted.front()];
				const bool wantsList = property.value("type", Json()) == "array";
				if (wantsList && !value.is_array())
					value = Json::array({ std::move(value) });
				else if (!wantsList && value.is_array())
				{
					if (value.size() != 1)
						continue;
					Json only = value.front();
					value = std::move(only);
				}
				if (!adapted)
					adapted = params;
				adapted->erase(given.front());
				(*adapted)[wanted.front()] = std::move(value);
			}
			return adapted;
		}

		bool IsLowerCamelSegment(std::string_view segment)
		{
			if (segment.empty() || segment.front() < 'a' || segment.front() > 'z')
				return false;
			return std::all_of(segment.begin(), segment.end(), [](char character) {
				return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9');
			});
		}

		std::string SummarizeViolations(const std::vector<SchemaViolation>& violations)
		{
			const SchemaViolation& first = violations.front();
			std::string text = first.Pointer.empty() ? first.Message : fmt::format("{}: {}", first.Pointer, first.Message);
			if (violations.size() > 1)
				text += fmt::format(" (and {} more problem{})", violations.size() - 1, violations.size() == 2 ? "" : "s");
			return text;
		}

		// Recursion guard for commands that run other commands (editor.batch).
		class DepthScope
		{
		public:
			explicit DepthScope(uint32_t& depth)
				: m_Depth(depth)
			{
				m_Depth++;
			}

			~DepthScope() { m_Depth--; }

			DepthScope(const DepthScope&) = delete;
			DepthScope& operator=(const DepthScope&) = delete;
		private:
			uint32_t& m_Depth;
		};

		constexpr uint32_t MaxNestingDepth = 8;

	}

	CommandRegistry::CommandRegistry(EditorContext* editor)
		: m_Editor(editor)
	{
	}

	bool CommandRegistry::IsValidName(std::string_view name)
	{
		std::vector<std::string_view> segments;
		size_t start = 0;
		while (true)
		{
			const size_t dot = name.find('.', start);
			segments.push_back(name.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start));
			if (dot == std::string_view::npos)
				break;
			start = dot + 1;
		}
		if (segments.size() < 2 || segments.size() > 3)
			return false;
		if (segments.size() == 3 && segments.front() != "plugin")
			return false;
		return std::all_of(segments.begin(), segments.end(), IsLowerCamelSegment);
	}

	void CommandRegistry::Register(CommandSpec specification, CommandHandler handler)
	{
		// Entries are referenced while a command runs: (un)registering then would move them.
		MP_CORE_ASSERT(m_Depth == 0, "Command '{}' registered while a command runs", specification.Name);
		MP_CORE_ASSERT(IsValidName(specification.Name), "Invalid command name '{}'", specification.Name);
		MP_CORE_ASSERT(!FindEntry(specification.Name), "Command '{}' is registered twice", specification.Name);
		MP_CORE_ASSERT(handler, "Command '{}' has no handler", specification.Name);
		MP_CORE_ASSERT(specification.Params.ToJson().value("type", "") == "object", "Command '{}': parameters must be an object schema", specification.Name);
		MP_CORE_ASSERT(specification.Result.ToJson().value("type", "") == "object", "Command '{}': results must be an object schema", specification.Name);
		MP_CORE_ASSERT(!(specification.HasFlag(CommandFlags::ReadOnly) && specification.HasFlag(CommandFlags::Undoable)), "Command '{}' cannot be read-only and undoable", specification.Name);
		MP_CORE_ASSERT(!(specification.HasFlag(CommandFlags::NonTransactional) && specification.HasFlag(CommandFlags::Undoable)), "Command '{}' cannot be non-transactional and undoable", specification.Name);

		Entry entry{ std::move(specification), std::move(handler) };
		const auto position = std::lower_bound(m_Entries.begin(), m_Entries.end(), entry.Specification.Name, [](const Entry& existing, const std::string& name) { return existing.Specification.Name < name; });
		m_Entries.insert(position, std::move(entry));
		m_Version++;
	}

	bool CommandRegistry::Unregister(std::string_view name)
	{
		MP_CORE_ASSERT(m_Depth == 0, "Command '{}' unregistered while a command runs", name);
		const auto it = std::find_if(m_Entries.begin(), m_Entries.end(), [name](const Entry& entry) { return entry.Specification.Name == name; });
		if (it == m_Entries.end())
			return false;
		m_Entries.erase(it);
		m_Version++;
		return true;
	}

	const CommandRegistry::Entry* CommandRegistry::FindEntry(std::string_view name) const
	{
		const auto it = std::lower_bound(m_Entries.begin(), m_Entries.end(), name, [](const Entry& entry, std::string_view key) { return entry.Specification.Name < key; });
		if (it == m_Entries.end() || it->Specification.Name != name)
			return nullptr;
		return &*it;
	}

	const CommandSpec* CommandRegistry::Find(std::string_view name) const
	{
		const Entry* entry = FindEntry(name);
		return entry ? &entry->Specification : nullptr;
	}

	std::vector<const CommandSpec*> CommandRegistry::GetCommands() const
	{
		std::vector<const CommandSpec*> commands;
		commands.reserve(m_Entries.size());
		for (const Entry& entry : m_Entries)
			commands.push_back(&entry.Specification);
		return commands;
	}

	std::vector<std::string> CommandRegistry::SuggestNames(std::string_view name) const
	{
		std::vector<std::string> names;
		for (const Entry& entry : m_Entries)
			names.push_back(entry.Specification.Name);
		// Also match "entity_create" (MCP spelling) and a bare action ("create").
		std::string dotted(name);
		std::replace(dotted.begin(), dotted.end(), '_', '.');
		std::vector<std::string> suggestions = Suggestions::Find(dotted, names, 5, 3);
		if (suggestions.empty())
		{
			for (const std::string& candidate : names)
			{
				if (suggestions.size() < 5 && candidate.ends_with("." + dotted))
					suggestions.push_back(candidate);
			}
		}
		return suggestions;
	}

	CommandResult CommandRegistry::Execute(std::string_view name, const Json& params, const CommandOptions& options)
	{
		const Entry* entry = FindEntry(name);
		if (!entry)
		{
			const std::vector<std::string> suggestions = SuggestNames(name);
			std::string hint = suggestions.empty() ? std::string("Call editor.commands for the list of commands.") : fmt::format("Did you mean {}? Call editor.commands for the list of commands.", Suggestions::Join(suggestions));
			return CommandError::Make(ErrorCode::MethodNotFound, fmt::format("Unknown command '{}'", name), std::move(hint)).WithData("suggestions", suggestions);
		}
		if (!m_Editor)
			return CommandError::Make(ErrorCode::Unsupported, fmt::format("'{}' needs a running editor", name), "Start one with: melaphyre start");
		if (m_Depth >= MaxNestingDepth)
			return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}': commands nest deeper than {} levels", name, MaxNestingDepth));

		DepthScope depth(m_Depth);
		const CommandResult result = Run(*entry, params, options);
		// Application.Quit() called by game code the command ran: play mode ends after the
		// command (and its undo step) finished, not one frame later.
		if (m_Depth == 1)
		{
			m_Editor->HandleScriptStopRequest();
			// A prefab the command wrote as a file: the next command sees its instances updated.
			m_Editor->UpdateChangedPrefabs();
		}

		const CommandSpec& specification = entry->Specification;
		if (options.Source == CommandSource::Remote || options.Source == CommandSource::Batch)
		{
			if (!result.IsOk())
				MP_WARN("[rpc] {} failed: {}", specification.Name, result.GetError().Message);
			else if (specification.HasFlag(CommandFlags::ReadOnly))
				MP_TRACE("[rpc] {}", specification.Name);
			else
				MP_INFO("[rpc] {}", specification.Name);
		}
		return result;
	}

	std::optional<CommandError> CommandRegistry::ValidateParams(const CommandSpec& specification, const Json& params)
	{
		const std::vector<SchemaViolation> violations = SchemaValidator::Validate(specification.Params.ToJson(), params);
		if (violations.empty())
			return std::nullopt;
		Json errors = Json::array();
		for (const SchemaViolation& violation : violations)
			errors.push_back(Json{ { "pointer", violation.Pointer }, { "message", violation.Message } });
		return CommandError::Make(ErrorCode::InvalidParams, fmt::format("{}: invalid parameters: {}", specification.Name, SummarizeViolations(violations)), fmt::format("Call editor.describe {{\"name\": \"{}\"}} for the parameter schema.", specification.Name))
			.WithData("errors", std::move(errors));
	}

	CommandResult CommandRegistry::Run(const Entry& entry, const Json& params, const CommandOptions& options)
	{
		const CommandSpec& specification = entry.Specification;
		static const Json s_EmptyParams = Json::object();
		const Json& arguments = params.is_null() ? s_EmptyParams : params;
		if (!arguments.is_object())
			return CommandError::Make(ErrorCode::InvalidParams, fmt::format("{}: the parameters must be a JSON object, got {}", specification.Name, arguments.type_name()), "Pass named parameters, for example {\"entity\": \"Player\"}.");

		// The names the command does not know may be those its siblings use for the same thing.
		if (std::optional<Json> adapted = AdaptReferenceNames(specification.Params.ToJson(), arguments))
			return Run(entry, *adapted, options);
		if (std::optional<CommandError> invalid = ValidateParams(specification, arguments))
			return *invalid;

		EditorContext& editor = *m_Editor;
		if (specification.HasFlag(CommandFlags::RequiresProject) && !editor.HasProject())
			return CommandError::Make(ErrorCode::NoProject, fmt::format("{} needs an open project", specification.Name), "Call project.open {\"path\": ...} or project.create {\"path\": ...} first.");
		if (specification.PlayMode == PlayModePolicy::EditOnly && editor.IsPlaying())
			return CommandError::Make(ErrorCode::WrongPlayMode, fmt::format("{} is not available in play mode", specification.Name), "Call play.stop first.").WithData("state", std::string(PlayStateName(editor))).WithData("allowed", "edit");
		if (specification.PlayMode == PlayModePolicy::PlayOnly && !editor.IsPlaying())
			return CommandError::Make(ErrorCode::WrongPlayMode, fmt::format("{} needs play mode", specification.Name), "Call play.start first (play.start {\"paused\": true} for deterministic tests).").WithData("state", "edit").WithData("allowed", "play");
		// While the game is stopped in the Lua debugger it is frozen in the middle of a frame: only commands
		// that cannot run its scripts or change the playing scene run (Docs/Design/LuaDebugger.md §7.1).
		if (const LuaStopInfo* stop = LuaDebugger::Get().GetStop(); stop && !specification.HasFlag(CommandFlags::ReadOnly) && !specification.HasFlag(CommandFlags::DebuggerSafe))
		{
			return CommandError::Make(ErrorCode::DebuggerStopped, fmt::format("{} cannot run while the game is stopped in the Lua debugger ({})", specification.Name, stop->Description),
				"Continue or step first (debug.continue, debug.stepOver, ...); read-only commands and the debug.* commands work while it is stopped.")
				.WithData("stop", stop->Description);
		}
		// A command of an atomic batch may run game scripts that stop in the debugger: play.stop, play.pause
		// and editor.quit (DebuggerSafe) still run then. play.stop only ends the stopped scripts at that
		// point; play itself stops after the batch.
		const bool stoppedInBatch = specification.HasFlag(CommandFlags::DebuggerSafe) && editor.IsGameCodeRunning();
		if (specification.HasFlag(CommandFlags::NonTransactional) && editor.GetUndo().HasOpenTransaction() && !stoppedInBatch)
			return CommandError::Make(ErrorCode::NotAllowed, fmt::format("{} switches the project, scene or play state and cannot run inside an atomic editor.batch", specification.Name), "Run the batch with \"atomic\": false, or call it outside the batch.");

		UndoSystem& undo = editor.GetUndo();
		const bool undoable = specification.HasFlag(CommandFlags::Undoable);
		const size_t openBefore = undo.GetOpenTransactionCount();
		UndoTransaction* transaction = undoable ? &undo.Begin(specification.Title, options, editor.GetSelection().Get()) : nullptr;

		CommandContext context(*this, editor, specification, options, arguments, transaction);
		std::optional<CommandResult> result;
		try
		{
			// Game code a command runs between frames (lua.exec, OnCreate of added components)
			// reads the injected game input, as it does during frames.
			EditorContext::GameInputScope input(editor);
			result = entry.Handler(context, arguments);
		}
		catch (const std::exception& exception)
		{
			// Handlers do not throw; an exception from a library they use is an editor bug.
			MP_ERROR("Command '{}' raised an exception: {}", specification.Name, exception.what());
			result = CommandError::Make(ErrorCode::InternalError, fmt::format("{} failed unexpectedly: {}", specification.Name, exception.what())).WithData("detail", exception.what());
		}
		catch (...)
		{
			MP_ERROR("Command '{}' raised an unknown exception", specification.Name);
			result = CommandError::Make(ErrorCode::InternalError, fmt::format("{} failed unexpectedly", specification.Name));
		}
		if (result->IsOk() && !result->GetValue().is_object())
		{
			MP_ERROR("Command '{}' returned {} instead of an object", specification.Name, result->GetValue().type_name());
			result = CommandError::Make(ErrorCode::InternalError, fmt::format("{} returned a malformed result", specification.Name));
		}

		// Transactions a failed handler left open (editor.batch opens its own) are rolled back, so
		// one failure cannot swallow every later undo step.
		const size_t ownOpen = openBefore + (undoable ? 1 : 0);
		while (undo.GetOpenTransactionCount() > ownOpen)
		{
			MP_ERROR("Command '{}' left an undo transaction open; rolling it back", specification.Name);
			undo.Rollback(editor);
		}
		if (undoable && undo.GetOpenTransactionCount() == ownOpen)
		{
			if (result->IsOk())
				undo.Commit(editor);
			else
				undo.Rollback(editor);
		}
		return std::move(*result);
	}

}
