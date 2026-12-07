#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Input/InputActionSystem.h"
#include "Melaphyre/Input/InputBindingOverrides.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// inputActions.*: the project's input action maps one action at a time, the player's binding overrides, and
// the play scene's live actions (values, map enable flags, interactive rebinding) for AI agents
// (Docs/Design/InputActions.md §7). project.getSettings / project.setSettings carry the whole Input section.

namespace Melaphyre::BuiltinCommands {

	namespace {

		Json ActionToJson(const InputActionDefinition& action)
		{
			InputActionSettings settings;
			InputActionMapDefinition& map = settings.Maps.emplace_back();
			map.Actions.push_back(action);
			const Value value = settings.ToValue();
			return ValueToJson(value.Find("Maps")->GetArray()[0].Find("Actions")->GetArray()[0]);
		}

		// Parses one action through the settings reader, so its errors and limits are the file's.
		Expected<InputActionDefinition> ActionFromJson(const Json& json)
		{
			Result<Value> value = ValueFromJson(json);
			if (value.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("action: {}", value.GetError())).WithData("field", std::string("action"));
			Value map = Value::Map();
			map.Set("Name", Value::String("Map"));
			map.Set("Actions", Value::Array({ *value }));
			Value root = Value::Map();
			root.Set("Maps", Value::Array({ std::move(map) }));
			Result<InputActionSettings> settings = InputActionSettings::FromValue(root);
			if (settings.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, settings.GetError()).WithData("field", std::string("action"));
			return std::move(settings->Maps[0].Actions[0]);
		}

		Json SlotsToJson(const std::vector<InputBindingSlot>& slots)
		{
			Json result = Json::array();
			for (const InputBindingSlot& slot : slots)
			{
				result.push_back(Json{ { "slot", slot.Slot },
					{ "binding", slot.Binding },
					{ "composite", InputCompositeTypeToString(slot.Composite) },
					{ "part", slot.Part },
					{ "path", slot.Path },
					{ "defaultPath", slot.DefaultPath },
					{ "overridden", slot.Overridden },
					{ "displayName", slot.DisplayName } });
			}
			return result;
		}

		// The play scene's actions; null (with the error) in edit mode.
		InputActionSet* PlayActions(CommandContext& context, std::optional<CommandError>& error)
		{
			EditorContext& editor = context.GetEditor();
			InputActionSystem* system = editor.IsPlaying() ? editor.GetActiveScene().GetSystem<InputActionSystem>() : nullptr;
			if (!system)
				error = CommandError::Make(ErrorCode::WrongPlayMode, "Input actions run in Play mode", "Call play.start first.");
			return system ? &system->GetActions() : nullptr;
		}

		Expected<uint32_t> FindAction(const InputActionSet& actions, const std::string& name)
		{
			if (std::optional<uint32_t> action = actions.FindAction(name))
				return *action;
			std::vector<std::string> names;
			for (uint32_t action = 0; action < actions.GetActionCount(); action++)
				names.push_back(fmt::format("{}/{}", actions.GetMapName(action), actions.GetDefinition(action).Name));
			const std::vector<std::string> close = Suggestions::Find(name, names, 2);
			return CommandError::Make(ErrorCode::NotFound, fmt::format("There is no input action '{}'", name), close.empty() ? fmt::format("Actions: {}", Suggestions::Join(names)) : fmt::format("Did you mean {}?", Suggestions::Join(close)))
				.WithData("action", name)
				.WithData("suggestions", close);
		}

		Json StateJson(const InputActionSet& actions)
		{
			Json maps = Json::object();
			for (uint32_t map = 0; map < actions.GetSettings().Maps.size(); map++)
				maps[actions.GetSettings().Maps[map].Name] = actions.IsMapEnabled(map);
			Json values = Json::array();
			for (uint32_t action = 0; action < actions.GetActionCount(); action++)
			{
				const InputActionValue& value = actions.GetValue(action);
				values.push_back(Json{ { "name", fmt::format("{}/{}", actions.GetMapName(action), actions.GetDefinition(action).Name) },
					{ "type", InputActionTypeToString(actions.GetDefinition(action).Type) },
					{ "value", JsonUtils::Number(value.Value) },
					{ "vector", Json::array({ JsonUtils::Number(value.Vector.x), JsonUtils::Number(value.Vector.y) }) },
					{ "pressed", value.Pressed },
					{ "pressedThisFrame", value.PressedThisFrame },
					{ "releasedThisFrame", value.ReleasedThisFrame } });
			}
			Json rebind = Json{ { "status", InputRebindStatusToString(actions.GetRebindStatus()) } };
			if (actions.GetRebindAction())
			{
				rebind["action"] = fmt::format("{}/{}", actions.GetMapName(*actions.GetRebindAction()), actions.GetDefinition(*actions.GetRebindAction()).Name);
				rebind["slot"] = actions.GetRebindSlot();
			}
			rebind["path"] = actions.GetRebindStatus() == InputRebindStatus::Completed ? Json(actions.GetRebindPath()) : Json(nullptr);
			return Json{ { "maps", std::move(maps) }, { "actions", std::move(values) }, { "rebind", std::move(rebind) } };
		}

		Json OverridesJson()
		{
			Json overrides = Json::object();
			for (const auto& [key, entry] : InputBindingOverrides::GetAll())
				overrides[key] = entry.Path;
			return overrides;
		}

		// Applies changed settings: undo snapshot, save, notify.
		std::optional<CommandError> StoreSettings(CommandContext& context, InputActionSettings settings)
		{
			if (Result<void> valid = settings.Validate(); valid.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, valid.GetError()).WithData("field", std::string("Input"));
			EditorContext& editor = context.GetEditor();
			context.TouchProjectSettings();
			editor.GetProject()->GetSettings().Input = std::move(settings);
			if (std::optional<CommandError> saved = editor.SaveProjectSettings())
				return saved;
			editor.OnProjectSettingsChanged();
			return std::nullopt;
		}

		CommandError MapNotFound(const InputActionSettings& settings, const std::string& name)
		{
			std::vector<std::string> names;
			for (const InputActionMapDefinition& map : settings.Maps)
				names.push_back(map.Name);
			return CommandError::Make(ErrorCode::NotFound, fmt::format("There is no action map '{}'", name), fmt::format("Maps: {}", Suggestions::Join(names))).WithData("map", name);
		}

		// One of the schema's device names.
		InputDevice ParseDevice(std::string_view name)
		{
			if (name == "Keyboard")
				return InputDevice::Keyboard;
			if (name == "Mouse")
				return InputDevice::Mouse;
			return InputDevice::Gamepad;
		}

		Schema ActionSchema()
		{
			return Schema::Object()
				.Required("Name", Schema::String().MinLength(1).MaxLength(64))
				.Property("Type", Schema::Enum({ "Button", "Value", "Vector2" }).Default("Button"))
				.Property("Bindings", Schema::Array(Schema::Object().AnyProperties()).MaxItems(32).Description("{\"Path\": \"Keyboard/Space\"}, {\"Composite\": \"Axis\", \"Negative\", \"Positive\"} or {\"Composite\": \"Vector2\", \"Up\", \"Down\", \"Left\", \"Right\"}; optional \"Modifier\" (a button path), \"DeadZone\" (0 to 0.95), \"Scale\"."))
				.Description("An input action as in the project file.");
		}

	}

	void RegisterInputActionCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "inputActions.get", "Get input actions")
			.Summary("Returns the project's input action maps (or one map) and the player's binding overrides.")
			.Description("Control paths: Keyboard/<Key> (W, Space, LeftShift; Shift, Control, Alt, Super for either side), Mouse/<Left|Right|Middle|Button3..7|Delta|DeltaX|DeltaY|Scroll|ScrollX|ScrollY>, "
						 "Gamepad/<A|B|X|Y|LeftBumper|...|DpadUp|LeftX|LeftY|RightX|RightY|LeftTrigger|RightTrigger|LeftStick|RightStick>. Sticks and mouse Y read +Y up. "
						 "Overrides are the player's rebound controls (<user data>/Prefs/<project>.input.yaml), keyed \"Map/Action/slot\" (slots count every binding part from 0).")
			.Params(Schema::Object().Property("map", Schema::String().Description("Only this map.")))
			.Result(Schema::Object().Required("maps", Schema::Array(Schema::Object().AnyProperties())).Required("overrides", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Errors({ ErrorCode::NotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const InputActionSettings& settings = context.GetEditor().GetProject()->GetSettings().Input;
			Json maps = ValueToJson(settings.ToValue())["Maps"];
			if (params.contains("map"))
			{
				const std::string name = context.GetString("map");
				const InputActionMapDefinition* map = settings.FindMap(name);
				if (!map)
					return MapNotFound(settings, name);
				Json only = Json::array();
				for (const Json& entry : maps)
				{
					if (entry.value("Name", std::string()) == name)
						only.push_back(entry);
				}
				maps = std::move(only);
			}
			return Json{ { "maps", std::move(maps) }, { "overrides", OverridesJson() } };
		});

		CommandBuilder(registry, "inputActions.setAction", "Add or change an input action")
			.Summary("Adds an action to a map (creating the map) or replaces the action with the same name, and saves the project.")
			.Description("The action is validated like the project file: names without '/', known control paths, composite parts that are buttons, 2D controls only on Vector2 actions. "
						 "`index` places a new action (default: last); a replaced action keeps its place.")
			.Params(Schema::Object()
					.Required("map", Schema::String().MinLength(1).MaxLength(64))
					.Required("action", ActionSchema())
					.Property("index", Schema::Integer().Range(0, 255).Description("Position of a new action in the map.")))
			.Result(Schema::Object().Required("map", Schema::String()).Required("action", Schema::Object().AnyProperties()).Required("created", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::InvalidValue, ErrorCode::IoError })
			.Example("WASD movement", Json::parse(R"({"map":"Player","action":{"Name":"Move","Type":"Vector2","Bindings":[{"Composite":"Vector2","Up":"Keyboard/W","Down":"Keyboard/S","Left":"Keyboard/A","Right":"Keyboard/D"},{"Path":"Gamepad/LeftStick","DeadZone":0.15}]}})"))
			.Example("Sprint while Shift is held", Json::parse(R"({"map":"Player","action":{"Name":"Sprint","Type":"Button","Bindings":[{"Path":"Keyboard/W","Modifier":"Keyboard/Shift"}]}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<InputActionDefinition> action = ActionFromJson(params["action"]);
			if (!action)
				return action.GetError();
			InputActionSettings settings = context.GetEditor().GetProject()->GetSettings().Input;
			const std::string mapName = context.GetString("map");
			if (!InputActionSettings::IsValidName(mapName))
				return CommandError::Make(ErrorCode::InvalidValue, "map: the name must be 1 to 64 characters without '/' or control characters").WithData("field", std::string("map"));
			InputActionMapDefinition* map = settings.FindMap(mapName);
			if (!map)
			{
				map = &settings.Maps.emplace_back();
				map->Name = mapName;
			}
			bool created = false;
			if (InputActionDefinition* existing = map->FindAction(action->Name))
				*existing = *action;
			else
			{
				created = true;
				const size_t index = params.contains("index") ? std::min(static_cast<size_t>(context.GetInteger("index")), map->Actions.size()) : map->Actions.size();
				map->Actions.insert(map->Actions.begin() + static_cast<std::ptrdiff_t>(index), *action);
			}
			const Json actionJson = ActionToJson(*action);
			if (std::optional<CommandError> stored = StoreSettings(context, std::move(settings)))
				return *stored;
			return Json{ { "map", mapName }, { "action", actionJson }, { "created", created } };
		});

		CommandBuilder(registry, "inputActions.removeAction", "Remove an input action or map")
			.Summary("Removes an action from a map, or the whole map when no action is given, and saves the project.")
			.Params(Schema::Object().Required("map", Schema::String()).Property("action", Schema::String().Description("The action; omit to remove the map.")))
			.Result(Schema::Object().Required("removed", Schema::String().Description("\"Map\" or \"Map/Action\".")))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::IoError })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			InputActionSettings settings = context.GetEditor().GetProject()->GetSettings().Input;
			const std::string mapName = context.GetString("map");
			auto isMap = [&](const InputActionMapDefinition& candidate) {
				return candidate.Name == mapName;
			};
			auto map = std::find_if(settings.Maps.begin(), settings.Maps.end(), isMap);
			if (map == settings.Maps.end())
				return MapNotFound(settings, mapName);
			std::string removed = mapName;
			if (params.contains("action"))
			{
				const std::string actionName = context.GetString("action");
				auto isAction = [&](const InputActionDefinition& candidate) {
					return candidate.Name == actionName;
				};
				auto action = std::find_if(map->Actions.begin(), map->Actions.end(), isAction);
				if (action == map->Actions.end())
					return CommandError::Make(ErrorCode::NotFound, fmt::format("Map '{}' has no action '{}'", mapName, actionName)).WithData("action", actionName);
				map->Actions.erase(action);
				removed = fmt::format("{}/{}", mapName, actionName);
			}
			else
				settings.Maps.erase(map);
			if (std::optional<CommandError> stored = StoreSettings(context, std::move(settings)))
				return *stored;
			return Json{ { "removed", removed } };
		});

		CommandBuilder(registry, "inputActions.setMap", "Add or change an action map")
			.Summary("Creates an action map, renames it or sets whether it is enabled when a scene starts, and saves the project.")
			.Params(Schema::Object()
					.Required("map", Schema::String().MinLength(1).MaxLength(64))
					.Property("enabled", Schema::Boolean().Description("Enabled when a scene starts (scripts enable and disable maps while it plays)."))
					.Property("rename", Schema::String().MinLength(1).MaxLength(64).Description("A new name.")))
			.Result(Schema::Object().Required("map", Schema::Object().AnyProperties()).Required("created", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::InvalidValue, ErrorCode::IoError })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			InputActionSettings settings = context.GetEditor().GetProject()->GetSettings().Input;
			const std::string mapName = context.GetString("map");
			InputActionMapDefinition* map = settings.FindMap(mapName);
			const bool created = map == nullptr;
			if (!map)
			{
				map = &settings.Maps.emplace_back();
				map->Name = mapName;
			}
			if (params.contains("enabled"))
				map->Enabled = context.GetBool("enabled");
			if (params.contains("rename"))
				map->Name = context.GetString("rename");
			const std::string finalName = map->Name;
			if (std::optional<CommandError> stored = StoreSettings(context, std::move(settings)))
				return *stored;
			Json maps = ValueToJson(context.GetEditor().GetProject()->GetSettings().Input.ToValue())["Maps"];
			Json result = Json::object();
			for (const Json& entry : maps)
			{
				if (entry.value("Name", std::string()) == finalName)
					result = entry;
			}
			return Json{ { "map", std::move(result) }, { "created", created } };
		});

		CommandBuilder(registry, "inputActions.override", "Set a player binding override")
			.Summary("Rebinds one slot of an action for the player (saved in the user data directory, like a rebind in the game), or removes the override with path null.")
			.Description("Works in edit and play mode (overrides are shared by every scene). A path equal to the project's removes the override. `slot` counts every binding part from 0 (see inputActions.get).")
			.Params(Schema::Object()
					.Required("action", Schema::String().Description("\"Map/Action\" or \"Action\"."))
					.Required("slot", Schema::Integer().Range(0, 127))
					.Required("path", Schema::String().Nullable().Description("A control path, or null to remove the override.")))
			.Result(Schema::Object().Required("bindings", Schema::Array(Schema::Object().AnyProperties())).Required("overrides", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::RequiresProject)
			.Errors({ ErrorCode::NotFound, ErrorCode::InvalidValue })
			.Example("Jump on J", Json::parse(R"({"action":"Player/Jump","slot":0,"path":"Keyboard/J"})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			std::optional<CommandError> error;
			InputActionSet* playing = context.GetEditor().IsPlaying() ? PlayActions(context, error) : nullptr;
			// Edit mode: a set of the project's actions applies the same rules.
			InputActionSet editing;
			if (!playing)
				editing.Configure(context.GetEditor().GetProject()->GetSettings().Input);
			InputActionSet& actions = playing ? *playing : editing;
			Expected<uint32_t> action = FindAction(actions, context.GetString("action"));
			if (!action)
				return action.GetError();
			const uint32_t slot = static_cast<uint32_t>(context.GetInteger("slot"));
			Result<void> changed = params["path"].is_null() ? actions.RemoveBindingOverride(*action, slot) : actions.SetBindingOverride(*action, slot, params["path"].get<std::string>());
			if (changed.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, changed.GetError()).WithData("field", std::string("path"));
			return Json{ { "bindings", SlotsToJson(actions.GetBindings(*action)) }, { "overrides", OverridesJson() } };
		});

		CommandBuilder(registry, "inputActions.state", "Get live input actions")
			.Summary("Returns every action's value in the play scene's current frame, the map enable flags and the rebind status.")
			.Description("Drive input with input.key, input.gamepad, ... and play.step, then read the actions here.")
			.Result(Schema::Object().Required("maps", Schema::Object().AnyProperties()).Required("actions", Schema::Array(Schema::Object().AnyProperties())).Required("rebind", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			std::optional<CommandError> error;
			InputActionSet* actions = PlayActions(context, error);
			if (!actions)
				return *error;
			return StateJson(*actions);
		});

		CommandBuilder(registry, "inputActions.control", "Control live input actions")
			.Summary("Play mode: enables or disables action maps, starts or cancels an interactive rebind, and returns the live state.")
			.Description("`rebind` {action, slot, cancel?, devices?} waits for the next control injected with input.* (or pressed in the Game view) and makes it the slot's override; "
						 "`cancelRebind` stops a waiting one. Map changes last until Play stops.")
			.Params(Schema::Object()
					.Property("enableMaps", Schema::Array(Schema::String()).MaxItems(64))
					.Property("disableMaps", Schema::Array(Schema::String()).MaxItems(64))
					.Property("rebind", Schema::Object().Required("action", Schema::String()).Required("slot", Schema::Integer().Range(0, 127)).Property("cancel", Schema::String().Description("The control that cancels (default Keyboard/Escape; \"\" = none).")).Property("devices", Schema::Array(Schema::Enum({ "Keyboard", "Mouse", "Gamepad" })).MaxItems(3)))
					.Property("cancelRebind", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("maps", Schema::Object().AnyProperties()).Required("actions", Schema::Array(Schema::Object().AnyProperties())).Required("rebind", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::NotFound, ErrorCode::InvalidValue })
			.Example("Rebind Jump's first slot", Json::parse(R"({"rebind":{"action":"Player/Jump","slot":0}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			std::optional<CommandError> error;
			InputActionSet* actions = PlayActions(context, error);
			if (!actions)
				return *error;
			// Everything is resolved before anything changes: a bad name leaves the state as it was.
			std::vector<std::pair<uint32_t, bool>> mapChanges;
			for (const char* key : { "enableMaps", "disableMaps" })
			{
				if (!params.contains(key))
					continue;
				for (const Json& name : params[key])
				{
					const std::optional<uint32_t> map = actions->FindMap(name.get<std::string>());
					if (!map)
						return MapNotFound(actions->GetSettings(), name.get<std::string>());
					mapChanges.emplace_back(*map, std::string_view(key) == "enableMaps");
				}
			}
			// A new rebind replaces a waiting one, and it is the only step that can still fail: it goes first.
			if (context.GetBool("cancelRebind") && !params.contains("rebind"))
				actions->CancelRebind();
			if (params.contains("rebind"))
			{
				const Json& rebind = params["rebind"];
				Expected<uint32_t> action = FindAction(*actions, rebind["action"].get<std::string>());
				if (!action)
					return action.GetError();
				InputRebindOptions options;
				if (rebind.contains("cancel"))
					options.CancelPath = rebind["cancel"].get<std::string>();
				if (rebind.contains("devices"))
				{
					for (const Json& device : rebind["devices"])
						options.Devices.push_back(ParseDevice(device.get<std::string>()));
				}
				if (Result<void> started = actions->StartRebind(*action, static_cast<uint32_t>(rebind["slot"].get<int64_t>()), options); started.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, started.GetError()).WithData("field", std::string("rebind"));
			}
			for (const auto& [map, enabled] : mapChanges)
				actions->SetMapEnabled(map, enabled);
			return StateJson(*actions);
		});
	}

}
