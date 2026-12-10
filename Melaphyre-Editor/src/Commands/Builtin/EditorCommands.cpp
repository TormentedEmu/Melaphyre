#include "Commands/Builtin/BuiltinCommands.h"

#include "Commands/CommandCatalog.h"
#include "Editor/ViewportService.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Version.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <charconv>
#include <map>

namespace Melaphyre::BuiltinCommands {

	namespace {

		constexpr size_t MaxBatchSteps = 1000;

		Json SelectionToJson(CommandContext& context)
		{
			const SelectionState& state = context.GetEditor().GetSelection().Get();
			Json selection = Json::object();
			std::string_view kind = "none";
			if (state.Kind == SelectionKind::Entities)
				kind = "entities";
			else if (state.Kind == SelectionKind::Assets)
				kind = "assets";
			selection["kind"] = std::string(kind);
			Json entities = Json::array();
			for (UUID id : state.Entities)
			{
				if (Entity entity = context.GetScene().GetEntityByUUID(id); entity.IsValid())
					entities.push_back(CommandContext::EntityInfo(entity));
			}
			Json assets = Json::array();
			for (AssetHandle handle : state.Assets)
			{
				// A selected asset may have been deleted since.
				if (AssetManager::GetActive().GetAssetType(handle) != AssetType::None)
					assets.push_back(context.AssetInfo(handle));
			}
			selection["entities"] = std::move(entities);
			selection["assets"] = std::move(assets);
			selection["active"] = state.Active == 0 ? Json(nullptr) : Json(std::to_string(state.Active));
			return selection;
		}

		// "${step.path}" lookups in batch parameters.
		Expected<Json> LookUp(std::string_view expression, const std::map<std::string, Json, std::less<>>& results)
		{
			const size_t dot = expression.find('.');
			const std::string_view id = expression.substr(0, dot);
			const auto found = results.find(id);
			if (found == results.end())
				return CommandError::Make(ErrorCode::InvalidParams, fmt::format("'${{{}}}' refers to no earlier step with id '{}'", expression, id), "Give the step an \"id\" and refer to it from a later step.");
			const Json* current = &found->second;
			std::string_view rest = dot == std::string_view::npos ? std::string_view() : expression.substr(dot + 1);
			while (!rest.empty())
			{
				const size_t next = rest.find('.');
				const std::string token(rest.substr(0, next));
				rest = next == std::string_view::npos ? std::string_view() : rest.substr(next + 1);
				// from_chars, not stoull: a 20-digit index must fail as "no such element", not throw.
				size_t index = 0;
				const auto [end, parseError] = std::from_chars(token.data(), token.data() + token.size(), index);
				const bool isIndex = !token.empty() && parseError == std::errc() && end == token.data() + token.size();
				if (current->is_object() && current->contains(token))
					current = &(*current)[token];
				else if (current->is_array() && isIndex && index < current->size())
					current = &(*current)[index];
				else
					return CommandError::Make(ErrorCode::InvalidParams, fmt::format("'${{{}}}': the result of step '{}' has no '{}'", expression, id, token));
			}
			return *current;
		}

		Expected<Json> Substitute(const Json& value, const std::map<std::string, Json, std::less<>>& results)
		{
			if (value.is_array())
			{
				Json array = Json::array();
				for (const Json& element : value)
				{
					Expected<Json> substituted = Substitute(element, results);
					if (!substituted)
						return substituted;
					array.push_back(std::move(*substituted));
				}
				return array;
			}
			if (value.is_object())
			{
				Json object = Json::object();
				for (const auto& [key, element] : value.items())
				{
					Expected<Json> substituted = Substitute(element, results);
					if (!substituted)
						return substituted;
					object[key] = std::move(*substituted);
				}
				return object;
			}
			if (!value.is_string())
				return value;

			const std::string& text = value.get_ref<const std::string&>();
			// A whole-string placeholder keeps the referenced value's type.
			if (text.size() > 3 && text.starts_with("${") && text.back() == '}' && text.find("${", 2) == std::string::npos && text.find('}') == text.size() - 1)
				return LookUp(std::string_view(text).substr(2, text.size() - 3), results);

			std::string output;
			for (size_t i = 0; i < text.size(); i++)
			{
				if (text.compare(i, 3, "$${") == 0)
				{
					output += "${";
					i += 2;
					continue;
				}
				if (text.compare(i, 2, "${") == 0)
				{
					const size_t end = text.find('}', i + 2);
					if (end == std::string::npos)
						return CommandError::Make(ErrorCode::InvalidParams, fmt::format("Unterminated '${{' in \"{}\"", text), "Write $${ for a literal ${.");
					Expected<Json> found = LookUp(std::string_view(text).substr(i + 2, end - i - 2), results);
					if (!found)
						return found;
					output += found->is_string() ? found->get<std::string>() : JsonUtils::Dump(*found);
					i = end;
					continue;
				}
				output.push_back(text[i]);
			}
			return Json(std::move(output));
		}

		Json SceneSummary(CommandContext& context)
		{
			EditorContext& editor = context.GetEditor();
			Json scene = Json::object();
			scene["name"] = editor.GetEditScene().GetName();
			scene["path"] = editor.GetScenePath();
			scene["dirty"] = editor.IsSceneDirty();
			return scene;
		}

	}

	void RegisterEditorCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "editor.info", "Editor information")
			.Summary("Returns the editor's version and build identity, mode, process id, open project and play state.")
			.Description("The first call of a session: it tells whether a project is open (`project` is null otherwise), which scene is open and whether the scene renderer is available for `view.*` commands.")
			.Result(Schema::Object()
					.Required("editorVersion", Schema::String())
					.Required("buildIdentity", Schema::String().Description("version+sources[.dirty.digest] of the sources this editor was built from; exports need a runtime with the same identity."))
					.Required("buildConfiguration", Schema::Enum({ "Debug", "Release", "Dist" }))
					.Required("protocolVersion", Schema::Integer())
					.Required("mode", Schema::Enum({ "gui", "headless" }))
					.Required("pid", Schema::Integer())
					.Required("project", Schema::Object().Required("name", Schema::String()).Required("path", Schema::String()).Nullable())
					.Required("scene", Schema::Object().Required("name", Schema::String()).Required("path", Schema::String()).Required("dirty", Schema::Boolean()))
					.Required("playState", Schema::Ref("PlayState"))
					.Required("viewport", Schema::Object().Required("available", Schema::Boolean()))
					.Required("commandCount", Schema::Integer()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			Json result = Json::object();
			result["editorVersion"] = std::string(VersionString);
			result["buildIdentity"] = std::string(GetBuildInfo().Identity);
			result["buildConfiguration"] = std::string(GetBuildInfo().Configuration);
			result["protocolVersion"] = RemoteProtocolVersion;
			result["mode"] = editor.GetMode() == EditorMode::Gui ? "gui" : "headless";
			result["pid"] = Process::GetCurrentProcessID();
			if (const Ref<Project>& project = editor.GetProject())
				result["project"] = Json{ { "name", project->GetSettings().Name }, { "path", AssetPath::ToGenericUTF8(project->GetProjectDirectory()) } };
			else
				result["project"] = nullptr;
			result["scene"] = SceneSummary(context);
			result["playState"] = MakePlayState(editor);
			result["viewport"] = Json{ { "available", editor.GetViewportService() != nullptr } };
			result["commandCount"] = context.GetRegistry().GetCommands().size();
			return result;
		});

		CommandBuilder(registry, "editor.commands", "List commands")
			.Summary("Lists every command (optionally one family) with its summary and flags, or with full schemas.")
			.Description("The live catalogue, including commands added by plugins. Use `editor.describe` for one command's description, schemas, errors and examples. The static catalogue is also in Docs/EditorCommands.md.")
			.Params(Schema::Object()
					.Property("family", Schema::String().Description("Only this family, e.g. \"entity\"."))
					.Property("includeSchemas", Schema::Boolean().Default(false).Description("Add each command's params and result schemas.")))
			.Result(Schema::Object()
					.Required("commands", Schema::Array(Schema::Object().AnyProperties()))
					.Property("defs", Schema::Object().AnyProperties().Description("The shared $defs, with includeSchemas.")))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotFound })
			.Example("Every entity command", Json{ { "family", "entity" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const std::string family = context.GetString("family");
			const bool schemas = context.GetBool("includeSchemas");
			Json commands = Json::array();
			for (const CommandSpec* specification : context.GetRegistry().GetCommands())
			{
				if (family.empty() || specification->GetFamily() == family)
					commands.push_back(CommandCatalog::Summarize(*specification, schemas));
			}
			if (commands.empty() && !family.empty())
			{
				std::vector<std::string> families;
				for (const CommandSpec* specification : context.GetRegistry().GetCommands())
				{
					if (families.empty() || families.back() != specification->GetFamily())
						families.emplace_back(specification->GetFamily());
				}
				return CommandError::Make(ErrorCode::NotFound, fmt::format("There is no command family '{}'", family), fmt::format("Families: {}", Suggestions::Join(families))).WithData("kind", "family").WithData("name", family);
			}
			Json result = Json::object();
			result["commands"] = std::move(commands);
			if (schemas)
				result["defs"] = SchemaDefinitions::GetAll();
			return result;
		});

		CommandBuilder(registry, "editor.describe", "Describe a command")
			.Summary("Returns one command's description, parameter and result schemas, errors and examples.")
			.Params(Schema::Object().Required("name", Schema::String().MinLength(1).Description("Command name, e.g. \"entity.create\" (\"entity_create\" also works).")))
			.Result(Schema::Object().AnyProperties())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotFound })
			.Example("Describe entity.create", Json{ { "name", "entity.create" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			std::string name = context.GetString("name");
			std::replace(name.begin(), name.end(), '_', '.');
			const CommandSpec* specification = context.GetRegistry().Find(name);
			if (!specification)
			{
				const std::vector<std::string> suggestions = context.GetRegistry().SuggestNames(name);
				return CommandError::Make(ErrorCode::NotFound, fmt::format("Unknown command '{}'", name), suggestions.empty() ? std::string("Call editor.commands for the list.") : fmt::format("Did you mean {}?", Suggestions::Join(suggestions)))
					.WithData("kind", "command")
					.WithData("name", name)
					.WithData("suggestions", suggestions);
			}
			Json description = CommandCatalog::Describe(*specification);
			description["defs"] = SchemaDefinitions::GetAll();
			return description;
		});

		const auto undoRedo = [](bool undo) {
			return [undo](CommandContext& context, const Json&) -> CommandResult {
				EditorContext& editor = context.GetEditor();
				UndoSystem& history = editor.GetUndo();
				const uint32_t steps = static_cast<uint32_t>(context.GetInteger("steps"));
				Result<std::vector<std::string>> names = undo ? history.Undo(editor, steps) : history.Redo(editor, steps);
				if (names.IsError())
					return CommandError::Make(ErrorCode::Busy, names.GetError()).WithData("reason", names.GetError());
				Json result = Json::object();
				result[undo ? "undone" : "redone"] = *names;
				result["canUndo"] = history.CanUndo();
				result["canRedo"] = history.CanRedo();
				result["dirty"] = editor.IsSceneDirty();
				return context.Finish(std::move(result));
			};
		};

		CommandBuilder(registry, "editor.undo", "Undo")
			.Summary("Undoes the last changes (scene, assets, settings); in play mode, the play-mode changes.")
			.Description("Every undoable command is one step; an atomic `editor.batch` is one step. Returns the names of the undone steps (empty when there was nothing to undo).")
			.Params(Schema::Object().Property("steps", Schema::Integer().Range(1, 100).Default(1)))
			.Result(Schema::Object().Required("undone", Schema::Array(Schema::String())).Required("canUndo", Schema::Boolean()).Required("canRedo", Schema::Boolean()).Required("dirty", Schema::Boolean()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::NonTransactional)
			.Errors({ ErrorCode::Busy })
			.Handler(undoRedo(true));

		CommandBuilder(registry, "editor.redo", "Redo")
			.Summary("Redoes changes undone with editor.undo.")
			.Params(Schema::Object().Property("steps", Schema::Integer().Range(1, 100).Default(1)))
			.Result(Schema::Object().Required("redone", Schema::Array(Schema::String())).Required("canUndo", Schema::Boolean()).Required("canRedo", Schema::Boolean()).Required("dirty", Schema::Boolean()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::NonTransactional)
			.Errors({ ErrorCode::Busy })
			.Handler(undoRedo(false));

		CommandBuilder(registry, "editor.history", "Undo history")
			.Summary("Lists the undo history: entry names, the current position and whether the scene has unsaved changes.")
			.Params(Schema::Object().Property("limit", Schema::Integer().Range(1, 1000).Default(50).Description("Newest entries to return.")))
			.Result(Schema::Object()
					.Required("entries", Schema::Array(Schema::Object().Required("index", Schema::Integer()).Required("name", Schema::String()).Required("source", Schema::String()).Required("applied", Schema::Boolean())))
					.Required("position", Schema::Integer().Description("Entries before this index are applied."))
					.Required("canUndo", Schema::Boolean())
					.Required("canRedo", Schema::Boolean())
					.Required("dirty", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			UndoSystem& history = context.GetEditor().GetUndo();
			const std::vector<UndoHistoryEntry> entries = history.GetHistory();
			const size_t limit = static_cast<size_t>(context.GetInteger("limit"));
			Json list = Json::array();
			for (size_t i = entries.size() > limit ? entries.size() - limit : 0; i < entries.size(); i++)
				list.push_back(Json{ { "index", i }, { "name", entries[i].Name }, { "source", std::string(CommandSourceName(entries[i].Source)) }, { "applied", i < history.GetPosition() } });
			Json result = Json::object();
			result["entries"] = std::move(list);
			result["position"] = history.GetPosition();
			result["canUndo"] = history.CanUndo();
			result["canRedo"] = history.CanRedo();
			result["dirty"] = context.GetEditor().IsSceneDirty();
			return result;
		});

		CommandBuilder(registry, "editor.select", "Select")
			.Summary("Selects entities or assets (replace, add, remove or toggle); with neither, clears the selection.")
			.Description("The selection is what the future UI highlights and what `entity.duplicate`-style UI actions use; commands never depend on it. Pass `entities` or `assets`, not both.")
			.Params(Schema::Object()
					.Property("entities", Schema::Array(Schema::Ref("EntityRef")).MaxItems(10000))
					.Property("assets", Schema::Array(Schema::Ref("AssetRef")).MaxItems(10000))
					.Property("mode", Schema::Enum({ "replace", "add", "remove", "toggle" }).Default("replace")))
			.Result(Definition("Selection"))
			.Flags(CommandFlags::Idempotent | CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AssetNotFound })
			.Example("Select the player", Json{ { "entities", Json::array({ "Player" }) } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			if (params.contains("entities") && params.contains("assets"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass entities or assets, not both (the selection holds one kind)");
			EditorSelection& selection = context.GetEditor().GetSelection();
			const std::string mode = context.GetString("mode");
			SelectionState state = mode == "replace" ? SelectionState() : selection.Get();

			std::vector<uint64_t> items;
			SelectionKind kind = SelectionKind::None;
			if (params.contains("entities"))
			{
				Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
				if (!entities)
					return entities.GetError();
				for (const Entity& entity : *entities)
					items.push_back(entity.GetUUID());
				kind = SelectionKind::Entities;
			}
			else if (params.contains("assets"))
			{
				for (const Json& reference : params["assets"])
				{
					Expected<AssetHandle> asset = context.ResolveAsset(reference);
					if (!asset)
						return asset.GetError();
					items.push_back(*asset);
				}
				kind = SelectionKind::Assets;
			}
			if (kind != SelectionKind::None && state.Kind != kind)
				state = SelectionState();

			std::vector<uint64_t> current;
			for (UUID id : state.Entities)
				current.push_back(id);
			for (AssetHandle handle : state.Assets)
				current.push_back(handle);
			for (uint64_t item : items)
			{
				const auto found = std::find(current.begin(), current.end(), item);
				if (mode == "remove" || (mode == "toggle" && found != current.end()))
				{
					if (found != current.end())
						current.erase(found);
				}
				else if (found == current.end())
					current.push_back(item);
			}

			SelectionState updated;
			updated.Kind = current.empty() ? SelectionKind::None : (kind == SelectionKind::None ? state.Kind : kind);
			for (uint64_t item : current)
			{
				if (updated.Kind == SelectionKind::Entities)
					updated.Entities.push_back(item);
				else
					updated.Assets.push_back(item);
			}
			updated.Active = current.empty() ? 0 : current.back();
			selection.Set(std::move(updated));
			return SelectionToJson(context);
		});

		CommandBuilder(registry, "editor.selection", "Get the selection")
			.Summary("Returns the selected entities or assets.")
			.Result(Definition("Selection"))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult { return SelectionToJson(context); });

		CommandBuilder(registry, "editor.batch", "Run a batch")
			.Summary("Runs several commands in order; atomic batches (default) are all-or-nothing and one undo step.")
			.Description(
				"Each step is `{id?, method, params?}`. A string parameter that is exactly `\"${<id>.<path>}\"` is replaced by that earlier result's value (`\"${player.id}\"`, `\"${list.entities.0.id}\"`); inside longer strings the value is inserted as text; `$${` writes a literal `${`.\n\n"
				"`atomic: true` (default): the first failing step rolls everything back and the batch fails with that step's error (`data.failedStep`, `data.results`); the batch is one undo entry. Steps that switch the project, scene or play state (flag nonTransactional) are refused. Saving with `scene.save` inside is allowed.\n\n"
				"`atomic: false`: steps run one by one as separate undo entries; a failure stops the batch (or is skipped with `continueOnError`) and the result lists every step's outcome with `failed > 0`. Use it for setups that create projects, open scenes or play.")
			.Params(Schema::Object()
					.Required("steps", Schema::Array(Schema::Object().Property("id", Schema::String().MinLength(1).MaxLength(64).Description("Name for ${id.path} references in later steps.")).Required("method", Schema::String().MinLength(1)).Property("params", Schema::Object().AnyProperties())).MinItems(1).MaxItems(MaxBatchSteps))
					.Property("atomic", Schema::Boolean().Default(true))
					.Property("continueOnError", Schema::Boolean().Default(false).Description("With atomic: false, run the remaining steps after a failure."))
					.Property("undoName", Schema::String().MaxLength(256).Description("Name of the undo entry of an atomic batch.")))
			.Result(Schema::Object()
					.Required("results", Schema::Array(Schema::Object().Property("id", Schema::String()).Required("method", Schema::String()).Required("ok", Schema::Boolean()).Property("result", Schema::Object().AnyProperties()).Property("error", Schema::Object().AnyProperties())))
					.Required("succeeded", Schema::Integer())
					.Required("failed", Schema::Integer())
					.Property("transient", Schema::Boolean()))
			.Errors({ ErrorCode::NotAllowed })
			.Example("Create a player and give it a rigidbody", Json::parse(R"({"steps":[{"id":"player","method":"entity.create","params":{"name":"Player","preset":"Capsule","position":[0,1,0]}},{"method":"component.add","params":{"entities":["${player.id}"],"component":"Rigidbody","values":{"Mass":2}}}]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			const bool atomic = context.GetBool("atomic");
			const bool continueOnError = context.GetBool("continueOnError");
			if (atomic && continueOnError)
				return CommandError::Make(ErrorCode::InvalidParams, "continueOnError needs \"atomic\": false (an atomic batch stops at the first failure)");

			CommandOptions options;
			options.Source = context.GetOptions().Source == CommandSource::Remote ? CommandSource::Batch : context.GetOptions().Source;
			UndoSystem* undo = nullptr;
			if (atomic)
			{
				undo = &editor.GetUndo();
				const std::string undoName = context.GetString("undoName");
				undo->Begin(undoName.empty() ? std::string("Batch") : undoName, options, editor.GetSelection().Get());
			}

			std::map<std::string, Json, std::less<>> named;
			Json results = Json::array();
			size_t succeeded = 0;
			size_t failed = 0;
			const Json& steps = params["steps"];
			for (size_t i = 0; i < steps.size(); i++)
			{
				const Json& step = steps[i];
				const std::string method = step["method"].get<std::string>();
				Json entry = Json::object();
				if (step.contains("id"))
					entry["id"] = step["id"];
				entry["method"] = method;

				std::optional<CommandError> error;
				Json value;
				if (method == "editor.batch")
					error = CommandError::Make(ErrorCode::NotAllowed, "editor.batch cannot run inside a batch");
				else
				{
					Expected<Json> stepParams = Substitute(step.contains("params") ? step["params"] : Json::object(), named);
					if (!stepParams)
						error = stepParams.GetError();
					else
					{
						CommandResult result = context.GetRegistry().Execute(method, *stepParams, options);
						if (result.IsOk())
							value = std::move(result.GetValue());
						else
							error = result.GetError();
					}
				}

				if (error)
				{
					failed++;
					entry["ok"] = false;
					entry["error"] = error->ToJson();
					results.push_back(std::move(entry));
					if (atomic)
					{
						undo->Rollback(editor);
						CommandError failure = *error;
						failure.Message = fmt::format("Step {} ({}) failed: {}", i, method, error->Message);
						failure.WithData("failedStep", i).WithData("results", std::move(results));
						return failure;
					}
					if (!continueOnError)
						break;
					continue;
				}
				succeeded++;
				if (step.contains("id"))
					named[step["id"].get<std::string>()] = value;
				entry["ok"] = true;
				entry["result"] = std::move(value);
				results.push_back(std::move(entry));
			}
			if (atomic)
				undo->Commit(editor);

			Json result = Json::object();
			result["results"] = std::move(results);
			result["succeeded"] = succeeded;
			result["failed"] = failed;
			return context.Finish(std::move(result));
		});

		CommandBuilder(registry, "editor.notify", "Notify")
			.Summary("Shows a message to the person at the editor as a toast and logs it (headless: logs it).")
			.Params(Schema::Object()
					.Required("message", Schema::String().MinLength(1).MaxLength(500))
					.Property("title", Schema::String().MaxLength(100))
					.Property("severity", Schema::Enum({ "info", "success", "warning", "error" }).Default("info"))
					.Property("durationSeconds", Schema::Number().Range(0, 60).Description("0 or absent: 4 s for info and success, 8 s for warnings; errors stay until dismissed.")))
			.Result(Schema::Object())
			.Flags(CommandFlags::ReadOnly)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			NotificationSpecification notification;
			notification.Title = context.GetString("title");
			notification.Message = context.GetString("message");
			const std::string severity = context.GetString("severity");
			if (severity == "error")
				notification.Severity = NotificationSeverity::Error;
			else if (severity == "warning")
				notification.Severity = NotificationSeverity::Warning;
			else if (severity == "success")
				notification.Severity = NotificationSeverity::Success;
			if (context.Has("durationSeconds"))
				notification.DurationSeconds = static_cast<float>(context.GetNumber("durationSeconds"));
			context.GetEditor().GetNotifications().Post(std::move(notification));
			return Json::object();
		});

		CommandBuilder(registry, "editor.quit", "Quit the editor")
			.Summary("Ends the editor process after answering; refuses unsaved changes unless saved or forced.")
			.Description("`save: \"all\"` saves the open scene first. `force: true` quits anyway and writes the unsaved scene to `Library/Recovery/` (listed by project.info, restored with project.recover). Play mode is stopped first.")
			.Params(Schema::Object()
					.Property("save", Schema::Enum({ "none", "all" }).Default("none"))
					.Property("force", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("recoveryWritten", Schema::Boolean()))
			.Flags(CommandFlags::NonTransactional | CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::UnsavedChanges })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			const bool force = context.GetBool("force");
			const bool save = context.GetString("save") == "all";
			// Decided before play mode stops (the dirty state is the edit scene's), so a refused
			// quit leaves a play session running.
			const bool refuse = editor.IsSceneDirty() && !force && !save;
			if (!refuse && editor.IsPlaying())
				static_cast<void>(editor.StopPlay());
			if (save && editor.IsSceneDirty())
			{
				if (std::optional<CommandError> saved = editor.SaveScene({}))
					return *saved;
			}
			if (editor.IsSceneDirty() && !force)
				return CommandError::Make(ErrorCode::UnsavedChanges, fmt::format("The scene '{}' has unsaved changes", editor.GetScenePath().empty() ? std::string("(untitled)") : editor.GetScenePath()), "Pass \"save\": \"all\" to save them, or \"force\": true to quit and keep them in a recovery file.")
					.WithData("scenes", Json::array({ editor.GetScenePath() }));
			const bool recovery = force && editor.IsSceneDirty() && editor.HasProject();
			editor.RequestQuit({ recovery });
			MP_INFO("Quit requested{}", recovery ? " (unsaved changes go to a recovery file)" : "");
			return Json{ { "recoveryWritten", recovery } };
		});
	}

}
