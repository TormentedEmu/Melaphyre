#include "Commands/Builtin/BuiltinCommands.h"

#include "Commands/ControllerFromModel.h"

#include "Melaphyre/Animation/AnimationPreview.h"
#include "Melaphyre/Animation/AnimationSystem.h"
#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>

// Animator controllers and Animators through the command layer (Docs/Design/Animation.md §11): edits of
// .controller files are undoable (the file is recorded before it is written); play-mode commands drive a
// running Animator; animation.preview poses an Animator in edit mode without changing the scene.

namespace Melaphyre::BuiltinCommands {

	namespace {

		struct ControllerTarget
		{
			AssetHandle Handle = 0;
			std::string Path; // project-relative .controller file
		};

		Expected<ControllerTarget> ResolveController(CommandContext& context, const Json& reference)
		{
			Expected<AssetHandle> handle = context.ResolveAsset(reference, AssetType::AnimatorController);
			if (!handle)
				return handle.GetError();
			const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindRecord(*handle);
			if (!record || AssetPath::GetExtension(record->Path) != AnimatorControllerSerializer::FileExtension)
				return CommandError::Make(ErrorCode::ReadOnly, "The animator controller is not a .controller file of the project");
			return ControllerTarget{ *handle, record->Path };
		}

		std::filesystem::path Absolute(CommandContext& context, const std::string& path)
		{
			return AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), path);
		}

		Expected<AnimatorControllerData> LoadController(CommandContext& context, const ControllerTarget& target)
		{
			std::vector<std::string> warnings;
			Result<AnimatorControllerData> data = AnimatorControllerSerializer::LoadFromFile(Absolute(context, target.Path), &AssetManager::GetActive(), &warnings);
			if (data.IsError())
				return CommandError::Make(ErrorCode::InvalidFile, data.GetError()).WithData("path", target.Path);
			return std::move(*data);
		}

		// Writes the file (recorded for undo first) and imports or re-imports it.
		std::optional<CommandError> SaveController(CommandContext& context, const std::string& path, const AnimatorControllerData& data)
		{
			context.TouchNewFolders(path);
			context.TouchFile(path);
			const std::filesystem::path file = Absolute(context, path);
			if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
				return CommandError::Make(ErrorCode::IoError, folder.GetError()).WithData("path", path);
			if (Result<void> saved = AnimatorControllerSerializer::SaveToFile(data, file); saved.IsError())
				return CommandError::Make(ErrorCode::IoError, saved.GetError()).WithData("path", path);
			EditorAssetManager* assets = context.GetEditor().GetAssetManager();
			if (!assets)
				return std::nullopt;
			if (const AssetRecord* record = assets->GetRegistry().FindByExactPath(path))
			{
				if (Result<void> reimported = assets->ReimportAsset(record->Handle); reimported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, reimported.GetError()).WithData("path", path);
				return std::nullopt;
			}
			if (Result<AssetHandle> imported = assets->ImportAsset(path); imported.IsError())
				return CommandError::Make(ErrorCode::ImportFailed, imported.GetError()).WithData("path", path);
			return std::nullopt;
		}

		// Normalizes edited data; any repair it would make is an error here (edits never lose parts).
		std::optional<CommandError> Validate(AnimatorControllerData& data)
		{
			std::vector<std::string> problems;
			if (Result<void> normalized = data.Normalize(&problems); normalized.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, normalized.GetError());
			if (!problems.empty())
				return CommandError::Make(ErrorCode::InvalidValue, problems.front(), "Fix the references (state and parameter names, condition modes) and try again.").WithData("problems", problems);
			return std::nullopt;
		}

		// --- JSON ---------------------------------------------------------------------------------

		Json ConditionToWire(const AnimatorCondition& condition)
		{
			return Json{ { "Parameter", condition.Parameter }, { "Mode", std::string(AnimatorConditionModeToString(condition.Mode)) }, { "Threshold", condition.Threshold } };
		}

		Json TransitionToWire(const AnimatorTransition& transition)
		{
			Json conditions = Json::array();
			for (const AnimatorCondition& condition : transition.Conditions)
				conditions.push_back(ConditionToWire(condition));
			Json wire = { { "AnyState", transition.AnyState }, { "To", transition.To }, { "Duration", transition.Duration }, { "HasExitTime", transition.HasExitTime },
				{ "ExitTime", transition.ExitTime }, { "Offset", transition.Offset }, { "Conditions", std::move(conditions) } };
			if (!transition.AnyState)
				wire["From"] = transition.From;
			return wire;
		}

		Json ToWire(CommandContext& context, const AnimatorControllerData& data)
		{
			Json parameters = Json::array();
			for (const AnimatorParameter& parameter : data.Parameters)
			{
				Json wire = { { "Name", parameter.Name }, { "Type", std::string(AnimatorParameterTypeToString(parameter.Type)) } };
				if (parameter.Type == AnimatorParameterType::Bool)
					wire["Default"] = parameter.Default != 0.0;
				else if (parameter.Type != AnimatorParameterType::Trigger)
					wire["Default"] = parameter.Default;
				parameters.push_back(std::move(wire));
			}
			Json states = Json::array();
			for (const AnimatorState& state : data.States)
			{
				states.push_back(Json{ { "Name", state.Name }, { "Clip", context.AssetInfo(state.Clip) }, { "Speed", state.Speed }, { "Loop", state.Loop }, { "SpeedParameter", state.SpeedParameter } });
			}
			Json transitions = Json::array();
			for (const AnimatorTransition& transition : data.Transitions)
				transitions.push_back(TransitionToWire(transition));
			return Json{ { "Parameters", std::move(parameters) }, { "States", std::move(states) }, { "DefaultState", data.DefaultState }, { "Transitions", std::move(transitions) } };
		}

		template<typename Enum, size_t N>
		Expected<Enum> ParseEnum(const Json& value, std::string_view what, const std::array<std::string_view, N>& names)
		{
			if (value.is_string())
			{
				const std::string text = value.get<std::string>();
				for (size_t i = 0; i < names.size(); i++)
				{
					if (names[i] == text)
						return static_cast<Enum>(i);
				}
			}
			return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{} must be one of {}", what, fmt::join(names, ", ")));
		}

		// An optional boolean field: false when absent; anything but a boolean is an error.
		std::optional<CommandError> ReadBool(const Json& wire, const char* key, std::string_view what, bool& out)
		{
			if (!wire.contains(key))
				return std::nullopt;
			if (!wire[key].is_boolean())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: {} must be a boolean", what, key));
			out = wire[key].get<bool>();
			return std::nullopt;
		}

		constexpr std::array<std::string_view, 4> ParameterTypes = { "Float", "Int", "Bool", "Trigger" };
		constexpr std::array<std::string_view, 6> ConditionModes = { "If", "IfNot", "Greater", "Less", "Equals", "NotEqual" };

		Expected<AnimatorParameter> ParameterFromWire(const Json& wire)
		{
			if (!wire.is_object() || !wire.contains("Name") || !wire["Name"].is_string())
				return CommandError::Make(ErrorCode::InvalidValue, "a parameter needs a Name");
			AnimatorParameter parameter;
			parameter.Name = wire["Name"].get<std::string>();
			if (wire.contains("Type"))
			{
				Expected<AnimatorParameterType> type = ParseEnum<AnimatorParameterType>(wire["Type"], fmt::format("parameter '{}': Type", parameter.Name), ParameterTypes);
				if (!type)
					return type.GetError();
				parameter.Type = *type;
			}
			if (wire.contains("Default"))
			{
				const Json& value = wire["Default"];
				if (value.is_boolean())
					parameter.Default = value.get<bool>() ? 1.0 : 0.0;
				else if (value.is_number())
					parameter.Default = value.get<double>();
				else if (!value.is_null())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("parameter '{}': Default must be a number or a boolean", parameter.Name));
			}
			return parameter;
		}

		Expected<AnimatorState> StateFromWire(CommandContext& context, const Json& wire)
		{
			if (!wire.is_object() || !wire.contains("Name") || !wire["Name"].is_string())
				return CommandError::Make(ErrorCode::InvalidValue, "a state needs a Name");
			AnimatorState state;
			state.Name = wire["Name"].get<std::string>();
			if (wire.contains("Clip") && !wire["Clip"].is_null())
			{
				// AssetInfo objects (from animation.getController) and plain references both work.
				const Json& clip = wire["Clip"].is_object() && wire["Clip"].contains("handle") ? wire["Clip"]["handle"] : wire["Clip"];
				if (!clip.is_null())
				{
					Expected<AssetHandle> handle = context.ResolveAsset(clip, AssetType::AnimationClip);
					if (!handle)
						return handle.GetError();
					state.Clip = *handle;
				}
			}
			if (wire.contains("Speed"))
			{
				if (!wire["Speed"].is_number())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("state '{}': Speed must be a number", state.Name));
				state.Speed = Math::SaturateToFloat(wire["Speed"].get<double>()); // Normalize reports values out of range
			}
			if (wire.contains("Loop"))
			{
				if (!wire["Loop"].is_boolean())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("state '{}': Loop must be a boolean", state.Name));
				state.Loop = wire["Loop"].get<bool>();
			}
			if (wire.contains("SpeedParameter") && wire["SpeedParameter"].is_string())
				state.SpeedParameter = wire["SpeedParameter"].get<std::string>();
			return state;
		}

		Expected<AnimatorTransition> TransitionFromWire(const Json& wire)
		{
			if (!wire.is_object() || !wire.contains("To") || !wire["To"].is_string())
				return CommandError::Make(ErrorCode::InvalidValue, "a transition needs To (a state name)");
			AnimatorTransition transition;
			transition.To = wire["To"].get<std::string>();
			if (std::optional<CommandError> error = ReadBool(wire, "AnyState", fmt::format("the transition to '{}'", transition.To), transition.AnyState))
				return *error;
			if (!transition.AnyState)
			{
				if (!wire.contains("From") || !wire["From"].is_string())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("the transition to '{}' needs From (a state name) or AnyState: true", transition.To));
				transition.From = wire["From"].get<std::string>();
			}
			const auto number = [&](const char* key, float& out) -> std::optional<CommandError> {
				if (!wire.contains(key))
					return std::nullopt;
				if (!wire[key].is_number())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("transition to '{}': {} must be a number", transition.To, key));
				out = Math::SaturateToFloat(wire[key].get<double>());
				return std::nullopt;
			};
			for (const auto& [key, field] : { std::pair{ "Duration", &transition.Duration }, std::pair{ "ExitTime", &transition.ExitTime }, std::pair{ "Offset", &transition.Offset } })
			{
				if (std::optional<CommandError> error = number(key, *field))
					return *error;
			}
			if (std::optional<CommandError> error = ReadBool(wire, "HasExitTime", fmt::format("transition to '{}'", transition.To), transition.HasExitTime))
				return *error;
			if (wire.contains("Conditions"))
			{
				if (!wire["Conditions"].is_array())
					return CommandError::Make(ErrorCode::InvalidValue, "Conditions must be an array");
				for (const Json& entry : wire["Conditions"])
				{
					if (!entry.is_object() || !entry.contains("Parameter") || !entry["Parameter"].is_string())
						return CommandError::Make(ErrorCode::InvalidValue, "a condition needs a Parameter");
					AnimatorCondition condition;
					condition.Parameter = entry["Parameter"].get<std::string>();
					if (entry.contains("Mode"))
					{
						Expected<AnimatorConditionMode> mode = ParseEnum<AnimatorConditionMode>(entry["Mode"], fmt::format("condition on '{}': Mode", condition.Parameter), ConditionModes);
						if (!mode)
							return mode.GetError();
						condition.Mode = *mode;
					}
					if (entry.contains("Threshold"))
					{
						if (!entry["Threshold"].is_number())
							return CommandError::Make(ErrorCode::InvalidValue, fmt::format("condition on '{}': Threshold must be a number", condition.Parameter));
						condition.Threshold = entry["Threshold"].get<double>();
					}
					transition.Conditions.push_back(std::move(condition));
				}
			}
			return transition;
		}

		// Replaces the sections `values` has (Parameters, States, DefaultState, Transitions).
		std::optional<CommandError> ApplySections(CommandContext& context, AnimatorControllerData& data, const Json& values)
		{
			if (values.contains("Parameters"))
			{
				if (!values["Parameters"].is_array())
					return CommandError::Make(ErrorCode::InvalidValue, "Parameters must be an array");
				std::vector<AnimatorParameter> parameters;
				for (const Json& entry : values["Parameters"])
				{
					Expected<AnimatorParameter> parameter = ParameterFromWire(entry);
					if (!parameter)
						return parameter.GetError();
					parameters.push_back(std::move(*parameter));
				}
				data.Parameters = std::move(parameters);
			}
			if (values.contains("States"))
			{
				if (!values["States"].is_array())
					return CommandError::Make(ErrorCode::InvalidValue, "States must be an array");
				std::vector<AnimatorState> states;
				for (const Json& entry : values["States"])
				{
					Expected<AnimatorState> state = StateFromWire(context, entry);
					if (!state)
						return state.GetError();
					states.push_back(std::move(*state));
				}
				data.States = std::move(states);
			}
			if (values.contains("DefaultState"))
			{
				if (!values["DefaultState"].is_string())
					return CommandError::Make(ErrorCode::InvalidValue, "DefaultState must be a state name");
				data.DefaultState = values["DefaultState"].get<std::string>();
			}
			if (values.contains("Transitions"))
			{
				if (!values["Transitions"].is_array())
					return CommandError::Make(ErrorCode::InvalidValue, "Transitions must be an array");
				std::vector<AnimatorTransition> transitions;
				for (const Json& entry : values["Transitions"])
				{
					Expected<AnimatorTransition> transition = TransitionFromWire(entry);
					if (!transition)
						return transition.GetError();
					transitions.push_back(std::move(*transition));
				}
				data.Transitions = std::move(transitions);
			}
			return std::nullopt;
		}

		Schema ControllerValuesParam()
		{
			return Schema::Object().AnyProperties().Description(
				"Controller sections (each optional, replaced whole): Parameters [{Name, Type: Float|Int|Bool|Trigger, Default}], "
				"States [{Name, Clip: AssetRef, Speed, Loop, SpeedParameter}], DefaultState, "
				"Transitions [{From | AnyState: true, To, Duration, HasExitTime, ExitTime, Offset, Conditions [{Parameter, Mode: If|IfNot|Greater|Less|Equals|NotEqual, Threshold}]}].");
		}

		Schema FromModelParam()
		{
			constexpr std::string_view Text =
				"A model (.glb, .gltf, .fbx): one state per animation clip (at most 1024), in the model's order, and Idle (any case), "
				"else a clip with \"idle\" as a word of its name, else the first as the default state. Sections in `values` replace "
				"these (a `States` section without `DefaultState` starts at its first state). A model whose clips cannot be loaded "
				"fails (ImportFailed) instead of making an empty controller.";
			return Schema::Ref("AssetRef").Description(std::string(Text));
		}

		// The states of a controller made from a model's clips (fromModel).
		Expected<AnimatorControllerData> MakeFromModel(CommandContext& context, const Json& reference)
		{
			Expected<AssetHandle> model = context.ResolveAsset(reference, AssetType::Model);
			if (!model)
				return model.GetError();
			Expected<AnimatorControllerData> made = ControllerFromModel::Make(AssetManager::GetActive(), *model);
			if (!made)
			{
				CommandError error = made.GetError();
				error.Message = fmt::format("fromModel: {}", error.Message);
				return error.WithData("model", context.AssetInfo(*model));
			}
			return std::move(*made);
		}

		// Edits a controller: loads it, lets `edit` change the data, validates and saves. Returns the new values.
		template<typename Edit>
		CommandResult EditController(CommandContext& context, const Json& reference, Edit&& edit)
		{
			Expected<ControllerTarget> target = ResolveController(context, reference);
			if (!target)
				return target.GetError();
			Expected<AnimatorControllerData> data = LoadController(context, *target);
			if (!data)
				return data.GetError();
			Json extra = Json::object();
			if (std::optional<CommandError> error = edit(*data, extra))
				return *error;
			if (std::optional<CommandError> invalid = Validate(*data))
				return *invalid;
			if (std::optional<CommandError> saved = SaveController(context, target->Path, *data))
				return *saved;
			extra["controller"] = context.AssetInfo(target->Handle);
			extra["values"] = ToWire(context, *data);
			return extra;
		}

		// Renames something in a controller: `rename` changes the data and returns how many references
		// followed (reported as `countKey`). With `unchanged` (the name it already has) the controller is
		// checked and answered as it is, without a write or an undo entry.
		template<typename Rename>
		CommandResult RenameInController(CommandContext& context, const Json& reference, bool unchanged, std::string_view countKey, Rename&& rename)
		{
			if (!unchanged)
			{
				return EditController(context, reference, [&](AnimatorControllerData& data, Json& extra) -> std::optional<CommandError> {
					Expected<size_t> renamed = rename(data);
					if (!renamed)
						return renamed.GetError();
					extra[std::string(countKey)] = *renamed;
					return std::nullopt;
				});
			}
			Expected<ControllerTarget> target = ResolveController(context, reference);
			if (!target)
				return target.GetError();
			Expected<AnimatorControllerData> data = LoadController(context, *target);
			if (!data)
				return data.GetError();
			Expected<size_t> renamed = rename(*data);
			if (!renamed)
				return renamed.GetError();
			return Json{ { "controller", context.AssetInfo(target->Handle) }, { "values", ToWire(context, *data) }, { std::string(countKey), *renamed } };
		}

		// --- Play mode ----------------------------------------------------------------------------

		struct AnimatorCall
		{
			Entity Animator;
			AnimationSystem* System = nullptr;
		};

		Expected<AnimatorCall> ResolveAnimator(CommandContext& context, const Json& reference, bool needsSystem)
		{
			Expected<Entity> entity = context.ResolveEntity(reference);
			if (!entity)
				return entity.GetError();
			if (!entity->HasComponent<AnimatorComponent>())
				return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("Entity '{}' has no Animator", entity->GetName())).WithData("entity", CommandContext::EntityInfo(*entity)).WithData("component", "Animator");
			AnimationSystem* system = context.GetScene().GetSystem<AnimationSystem>();
			if (needsSystem && !system)
				return CommandError::Make(ErrorCode::WrongPlayMode, "Animators run while the scene plays", "Start play mode with play.start.");
			return AnimatorCall{ *entity, system };
		}

		CommandError AnimatorError(std::string message)
		{
			return CommandError::Make(ErrorCode::InvalidValue, std::move(message));
		}

	}

	void RegisterAnimationCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "animation.createController", "Create an animator controller")
			.Summary("Creates a .controller file (states, parameters and transitions of Animators), optionally with contents or with a state per clip of a model.")
			.Params(Schema::Object()
					.Required("path", Schema::Ref("ProjectPath"))
					.Property("fromModel", FromModelParam())
					.Property("values", ControllerValuesParam())
					.Property("overwrite", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AlreadyExists, ErrorCode::InvalidValue, ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::PathOutsideProject, ErrorCode::PathOutsideAssets, ErrorCode::ProtectedPath, ErrorCode::ReadOnly, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Example("A state per clip of a model", Json{ { "path", "Assets/Models/Hero.controller" }, { "fromModel", "Assets/Models/Hero.glb" } })
			.Example("Idle and walk", Json::parse(R"({"path":"Assets/Animation/Hero.controller","values":{"Parameters":[{"Name":"Speed","Type":"Float"}],"States":[{"Name":"Idle","Clip":"Assets/Models/Hero.glb#Animation:Idle"},{"Name":"Walk","Clip":"Assets/Models/Hero.glb#Animation:Walk"}],"Transitions":[{"From":"Idle","To":"Walk","Duration":0.2,"Conditions":[{"Parameter":"Speed","Mode":"Greater","Threshold":0.1}]},{"From":"Walk","To":"Idle","Duration":0.2,"Conditions":[{"Parameter":"Speed","Mode":"Less","Threshold":0.1}]}]}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::string> resolved = context.ResolveProjectPath(context.GetString("path"));
			if (!resolved)
				return resolved.GetError();
			std::string path = *resolved;
			if (AssetPath::GetExtension(path) != AnimatorControllerSerializer::FileExtension)
				path += std::string(AnimatorControllerSerializer::FileExtension);
			if (FileSystem::Exists(Absolute(context, path)) && !context.GetBool("overwrite"))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", path), "Pass \"overwrite\": true to replace it.").WithData("path", path);
			AnimatorControllerData data;
			if (params.contains("fromModel"))
			{
				Expected<AnimatorControllerData> made = MakeFromModel(context, params["fromModel"]);
				if (!made)
					return made.GetError();
				data = std::move(*made);
			}
			if (params.contains("values"))
			{
				const Json& values = params["values"];
				// The model's default state is one of its states: replaced states start at their first.
				if (values.contains("States") && !values.contains("DefaultState"))
					data.DefaultState.clear();
				if (std::optional<CommandError> applied = ApplySections(context, data, values))
					return *applied;
			}
			if (std::optional<CommandError> invalid = Validate(data))
				return *invalid;
			if (std::optional<CommandError> saved = SaveController(context, path, data))
				return *saved;
			Json info = context.AssetInfoForPath(path);
			return Json{ { "controller", info }, { "values", ToWire(context, data) } };
		});

		CommandBuilder(registry, "animation.getController", "Get an animator controller")
			.Summary("Returns a controller's parameters, states, default state and transitions.")
			.Params(Schema::Object().Required("controller", Schema::Ref("AssetRef")))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<ControllerTarget> target = ResolveController(context, params["controller"]);
			if (!target)
				return target.GetError();
			Expected<AnimatorControllerData> data = LoadController(context, *target);
			if (!data)
				return data.GetError();
			return Json{ { "controller", context.AssetInfo(target->Handle) }, { "values", ToWire(context, *data) } };
		});

		CommandBuilder(registry, "animation.setController", "Set animator controller sections")
			.Summary("Replaces sections of a controller (Parameters, States, DefaultState, Transitions) and saves it.")
			.Params(Schema::Object().Required("controller", Schema::Ref("AssetRef")).Required("values", ControllerValuesParam().MinProperties(1)))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::InvalidValue, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Example("Make walking faster", Json::parse(R"({"controller":"Assets/Animation/Hero.controller","values":{"States":[{"Name":"Idle","Clip":"Assets/Models/Hero.glb#Animation:Idle"},{"Name":"Walk","Clip":"Assets/Models/Hero.glb#Animation:Walk","Speed":1.4}]}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const Json& values = params["values"];
			return EditController(context, params["controller"], [&](AnimatorControllerData& data, Json&) { return ApplySections(context, data, values); });
		});

		CommandBuilder(registry, "animation.addState", "Add an animator state")
			.Summary("Adds a state that plays a clip.")
			.Params(Schema::Object()
					.Required("controller", Schema::Ref("AssetRef"))
					.Required("name", Schema::String().MinLength(1))
					.Property("clip", Schema::Ref("AssetRef"))
					.Property("speed", Schema::Number().Range(0.0, 100.0).Default(1.0))
					.Property("loop", Schema::Boolean().Default(true))
					.Property("speedParameter", Schema::String())
					.Property("default", Schema::Boolean().Default(false).Description("Make it the state the Animator starts in."))
					.Property("unique", Schema::Boolean().Default(false).Description("When a state has the name, number it (\"Walk 1\", \"Walk 2\", ...) instead of failing, as a clip dropped on an Animator does.")))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()).Required("state", Schema::String().Description("The new state's name.")))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::InvalidValue, ErrorCode::AlreadyExists, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Example("Add a clip as a state, numbered when the name is taken", Json::parse(R"({"controller":"Assets/Animation/Hero.controller","name":"Walk","clip":"Assets/Models/Hero.glb#Animation:Walk","unique":true})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return EditController(context, params["controller"], [&](AnimatorControllerData& data, Json& extra) -> std::optional<CommandError> {
				std::string name = context.GetString("name");
				if (data.FindState(name))
				{
					if (!context.GetBool("unique"))
						return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("The controller already has a state '{}'", name), "Pass \"unique\": true to add it under a free name.");
					const std::string base = name;
					for (size_t number = 1; data.FindState(name); number++)
						name = fmt::format("{} {}", base, number);
				}
				extra["state"] = name;
				AnimatorState state;
				state.Name = name;
				state.Speed = static_cast<float>(context.GetNumber("speed"));
				state.Loop = context.GetBool("loop");
				state.SpeedParameter = context.Has("speedParameter") ? context.GetString("speedParameter") : std::string();
				if (context.Has("clip"))
				{
					Expected<AssetHandle> clip = context.ResolveAsset(params["clip"], AssetType::AnimationClip);
					if (!clip)
						return clip.GetError();
					state.Clip = *clip;
				}
				data.States.push_back(std::move(state));
				if (context.GetBool("default") || data.States.size() == 1)
					data.DefaultState = name;
				return std::nullopt;
			});
		});

		CommandBuilder(registry, "animation.removeState", "Remove an animator state")
			.Summary("Removes a state and the transitions from and to it.")
			.Params(Schema::Object().Required("controller", Schema::Ref("AssetRef")).Required("name", Schema::String()))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()).Required("removedTransitions", Schema::Integer()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::NotFound, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return EditController(context, params["controller"], [&](AnimatorControllerData& data, Json& extra) -> std::optional<CommandError> {
				const std::string name = context.GetString("name");
				if (!data.FindState(name))
					return CommandError::Make(ErrorCode::NotFound, fmt::format("The controller has no state '{}'", name));
				std::erase_if(data.States, [&](const AnimatorState& state) { return state.Name == name; });
				const size_t removed = std::erase_if(data.Transitions, [&](const AnimatorTransition& transition) { return transition.To == name || (!transition.AnyState && transition.From == name); });
				if (data.DefaultState == name)
					data.DefaultState = data.States.empty() ? std::string() : data.States.front().Name;
				extra["removedTransitions"] = removed;
				return std::nullopt;
			});
		});

		CommandBuilder(registry, "animation.renameState", "Rename an animator state")
			.Summary("Renames a state; the default state and the transitions from and to it follow the new name.")
			.Description("Scripts that name the state (animator:Play(\"Run\")) are not changed. Renaming a state to the name it has changes nothing.")
			.Params(Schema::Object().Required("controller", Schema::Ref("AssetRef")).Required("name", Schema::String()).Required("newName", Schema::String().MinLength(1)))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()).Required("renamedTransitions", Schema::Integer().Description("How many transitions named the state.")))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::InvalidValue, ErrorCode::NotFound, ErrorCode::AlreadyExists, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Example("Call the imported clip's state Run", Json::parse(R"({"controller":"Assets/Animation/Hero.controller","name":"CharacterArmature|Run","newName":"Run"})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const std::string name = context.GetString("name");
			const std::string newName = context.GetString("newName");
			return RenameInController(context, params["controller"], name == newName, "renamedTransitions", [&](AnimatorControllerData& data) -> Expected<size_t> {
				if (!data.FindState(name))
					return CommandError::Make(ErrorCode::NotFound, fmt::format("The controller has no state '{}'", name));
				if (name == newName)
					return size_t(0);
				if (data.FindState(newName))
					return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("The controller already has a state '{}'", newName), "State names are unique within a controller.");
				for (AnimatorState& state : data.States)
				{
					if (state.Name == name)
						state.Name = newName;
				}
				if (data.DefaultState == name)
					data.DefaultState = newName;
				size_t renamed = 0;
				for (AnimatorTransition& transition : data.Transitions)
				{
					const bool from = !transition.AnyState && transition.From == name;
					const bool to = transition.To == name;
					if (from)
						transition.From = newName;
					if (to)
						transition.To = newName;
					renamed += from || to ? 1 : 0;
				}
				return renamed;
			});
		});

		CommandBuilder(registry, "animation.renameParameter", "Rename an animator parameter")
			.Summary("Renames a parameter; the conditions that test it and the states whose speed it scales follow the new name.")
			.Description("Scripts that name the parameter (animator:SetFloat(\"Speed\", 1)) are not changed. Renaming a parameter to the name it has changes nothing.")
			.Params(Schema::Object().Required("controller", Schema::Ref("AssetRef")).Required("name", Schema::String()).Required("newName", Schema::String().MinLength(1)))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()).Required("renamedConditions", Schema::Integer().Description("How many conditions tested the parameter.")))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::InvalidValue, ErrorCode::NotFound, ErrorCode::AlreadyExists, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const std::string name = context.GetString("name");
			const std::string newName = context.GetString("newName");
			return RenameInController(context, params["controller"], name == newName, "renamedConditions", [&](AnimatorControllerData& data) -> Expected<size_t> {
				if (!data.FindParameter(name))
					return CommandError::Make(ErrorCode::NotFound, fmt::format("The controller has no parameter '{}'", name));
				if (name == newName)
					return size_t(0);
				if (data.FindParameter(newName))
					return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("The controller already has a parameter '{}'", newName), "Parameter names are unique within a controller.");
				for (AnimatorParameter& parameter : data.Parameters)
				{
					if (parameter.Name == name)
						parameter.Name = newName;
				}
				for (AnimatorState& state : data.States)
				{
					if (state.SpeedParameter == name)
						state.SpeedParameter = newName;
				}
				size_t renamed = 0;
				for (AnimatorTransition& transition : data.Transitions)
				{
					for (AnimatorCondition& condition : transition.Conditions)
					{
						if (condition.Parameter != name)
							continue;
						condition.Parameter = newName;
						renamed++;
					}
				}
				return renamed;
			});
		});

		CommandBuilder(registry, "animation.addParameter", "Add an animator parameter")
			.Summary("Adds a Float, Int, Bool or Trigger parameter that transitions test and scripts set.")
			.Params(Schema::Object()
					.Required("controller", Schema::Ref("AssetRef"))
					.Required("name", Schema::String().MinLength(1))
					.Required("type", Schema::Enum({ "Float", "Int", "Bool", "Trigger" }))
					.Property("default", Schema::Number().Description("Float and Int values; Bool 0 or 1.")))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::InvalidValue, ErrorCode::AlreadyExists, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return EditController(context, params["controller"], [&](AnimatorControllerData& data, Json&) -> std::optional<CommandError> {
				const std::string name = context.GetString("name");
				if (data.FindParameter(name))
					return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("The controller already has a parameter '{}'", name));
				Expected<AnimatorParameterType> type = ParseEnum<AnimatorParameterType>(params["type"], "type", ParameterTypes);
				if (!type)
					return type.GetError();
				data.Parameters.push_back({ name, *type, context.Has("default") ? context.GetNumber("default") : 0.0 });
				return std::nullopt;
			});
		});

		CommandBuilder(registry, "animation.removeParameter", "Remove an animator parameter")
			.Summary("Removes a parameter, its conditions, and transitions left without conditions or exit time.")
			.Params(Schema::Object().Required("controller", Schema::Ref("AssetRef")).Required("name", Schema::String()))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()).Required("removedTransitions", Schema::Integer()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::NotFound, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return EditController(context, params["controller"], [&](AnimatorControllerData& data, Json& extra) -> std::optional<CommandError> {
				const std::string name = context.GetString("name");
				if (!data.FindParameter(name))
					return CommandError::Make(ErrorCode::NotFound, fmt::format("The controller has no parameter '{}'", name));
				std::erase_if(data.Parameters, [&](const AnimatorParameter& parameter) { return parameter.Name == name; });
				for (AnimatorState& state : data.States)
				{
					if (state.SpeedParameter == name)
						state.SpeedParameter.clear();
				}
				for (AnimatorTransition& transition : data.Transitions)
					std::erase_if(transition.Conditions, [&](const AnimatorCondition& condition) { return condition.Parameter == name; });
				extra["removedTransitions"] = std::erase_if(data.Transitions, [](const AnimatorTransition& transition) { return !transition.HasExitTime && transition.Conditions.empty(); });
				return std::nullopt;
			});
		});

		CommandBuilder(registry, "animation.addTransition", "Add an animator transition")
			.Summary("Adds a transition from a state (or any state) to another, with conditions, exit time and crossfade duration.")
			.Params(Schema::Object()
					.Required("controller", Schema::Ref("AssetRef"))
					.Required("to", Schema::String())
					.Property("from", Schema::String())
					.Property("anyState", Schema::Boolean().Default(false))
					.Property("duration", Schema::Number().Range(0.0, 60.0).Default(0.25).Description("Crossfade seconds."))
					.Property("hasExitTime", Schema::Boolean().Default(false))
					.Property("exitTime", Schema::Number().Range(0.0, 1.0e6).Default(1.0).Description("Normalized time of the source state."))
					.Property("offset", Schema::Number().Range(0.0, 1.0).Default(0.0))
					.Property("conditions", Schema::Array(Schema::Object().AnyProperties()).MaxItems(64).Description("[{Parameter, Mode: If|IfNot|Greater|Less|Equals|NotEqual, Threshold}]")))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()).Required("index", Schema::Integer()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::InvalidValue, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Example("Jump from anywhere", Json::parse(R"({"controller":"Assets/Animation/Hero.controller","anyState":true,"to":"Jump","duration":0.1,"conditions":[{"Parameter":"Jump","Mode":"If"}]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return EditController(context, params["controller"], [&](AnimatorControllerData& data, Json& extra) -> std::optional<CommandError> {
				Json wire = { { "To", context.GetString("to") }, { "AnyState", context.GetBool("anyState") }, { "Duration", context.GetNumber("duration") },
					{ "HasExitTime", context.GetBool("hasExitTime") }, { "ExitTime", context.GetNumber("exitTime") }, { "Offset", context.GetNumber("offset") } };
				if (context.Has("from"))
					wire["From"] = context.GetString("from");
				if (context.Has("conditions"))
					wire["Conditions"] = params["conditions"];
				Expected<AnimatorTransition> transition = TransitionFromWire(wire);
				if (!transition)
					return transition.GetError();
				extra["index"] = data.Transitions.size();
				data.Transitions.push_back(std::move(*transition));
				return std::nullopt;
			});
		});

		CommandBuilder(registry, "animation.removeTransition", "Remove an animator transition")
			.Summary("Removes the transition at an index of the controller's list.")
			.Params(Schema::Object().Required("controller", Schema::Ref("AssetRef")).Required("index", Schema::Integer().Range(0, 4095)))
			.Result(Schema::Object().Required("controller", Schema::Ref("AssetInfo")).Required("values", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::InvalidFile, ErrorCode::NotFound, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return EditController(context, params["controller"], [&](AnimatorControllerData& data, Json&) -> std::optional<CommandError> {
				const size_t index = static_cast<size_t>(context.GetInteger("index"));
				if (index >= data.Transitions.size())
					return CommandError::Make(ErrorCode::NotFound, fmt::format("The controller has {} transitions; there is no index {}", data.Transitions.size(), index));
				data.Transitions.erase(data.Transitions.begin() + static_cast<ptrdiff_t>(index));
				return std::nullopt;
			});
		});

		CommandBuilder(registry, "animation.play", "Play an animator state")
			.Summary("Switches a playing Animator to a state, at once or with a crossfade.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Required("state", Schema::String())
					.Property("crossFade", Schema::Number().Range(0.0, 60.0).Default(0.0).Description("Crossfade seconds (0: at once)."))
					.Property("normalizedTime", Schema::Number().Range(0.0, 1.0e6).Default(0.0)))
			.Result(Schema::Object().Required("state", Schema::String()).Required("inTransition", Schema::Boolean()))
			.Flags(CommandFlags::None)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue, ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<AnimatorCall> call = ResolveAnimator(context, params["entity"], true);
			if (!call)
				return call.GetError();
			const std::string state = context.GetString("state");
			const float time = static_cast<float>(context.GetNumber("normalizedTime"));
			const float duration = static_cast<float>(context.GetNumber("crossFade"));
			Result<void> played = duration > 0.0f ? call->System->CrossFade(call->Animator, state, duration, time) : call->System->Play(call->Animator, state, time);
			if (played.IsError())
				return AnimatorError(played.GetError());
			return Json{ { "state", *call->System->GetCurrentState(call->Animator) }, { "inTransition", *call->System->IsInTransition(call->Animator) } };
		});

		CommandBuilder(registry, "animation.setParameter", "Set an animator parameter")
			.Summary("Sets a parameter of a playing Animator: a number (Float, Int), a boolean (Bool), or true / false to set or reset a Trigger.")
			.Params(Schema::Object().Required("entity", Schema::Ref("EntityRef")).Required("name", Schema::String()).Required("value", Schema::AnyOf({ Schema::Number(), Schema::Boolean() }).Description("A number (Float, Int) or a boolean (Bool, Trigger).")))
			.Result(Schema::Object().Required("name", Schema::String()).Required("type", Schema::String()))
			.Flags(CommandFlags::None)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue, ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<AnimatorCall> call = ResolveAnimator(context, params["entity"], true);
			if (!call)
				return call.GetError();
			const std::string name = context.GetString("name");
			const AnimatorStateMachine* machine = call->System->GetStateMachine(call->Animator);
			if (!machine)
			{
				// The Animator has not updated yet: a query prepares its controller.
				if (Result<bool> has = call->System->HasState(call->Animator, name); has.IsError())
					return AnimatorError(has.GetError());
				machine = call->System->GetStateMachine(call->Animator);
			}
			const auto& parameters = machine->GetParameters();
			const auto found = std::find_if(parameters.begin(), parameters.end(), [&](const AnimatorStateMachine::ParameterInfo& parameter) { return parameter.Name == name; });
			if (found == parameters.end())
				return AnimatorError(fmt::format("The controller has no parameter '{}'", name));
			const Json& value = params["value"];
			Result<void> set;
			switch (found->Type)
			{
				case AnimatorParameterType::Float:
					if (!value.is_number())
						return AnimatorError(fmt::format("'{}' is a Float: the value must be a number", name));
					set = call->System->SetFloat(call->Animator, name, value.get<double>());
					break;
				case AnimatorParameterType::Int:
					if (!value.is_number_integer())
						return AnimatorError(fmt::format("'{}' is an Int: the value must be an integer", name));
					set = call->System->SetInteger(call->Animator, name, value.get<int64_t>());
					break;
				case AnimatorParameterType::Bool:
					if (!value.is_boolean())
						return AnimatorError(fmt::format("'{}' is a Bool: the value must be a boolean", name));
					set = call->System->SetBool(call->Animator, name, value.get<bool>());
					break;
				case AnimatorParameterType::Trigger:
					if (!value.is_boolean())
						return AnimatorError(fmt::format("'{}' is a Trigger: the value must be true (set) or false (reset)", name));
					set = value.get<bool>() ? call->System->SetTrigger(call->Animator, name) : call->System->ResetTrigger(call->Animator, name);
					break;
			}
			if (set.IsError())
				return AnimatorError(set.GetError());
			return Json{ { "name", name }, { "type", std::string(AnimatorParameterTypeToString(found->Type)) } };
		});

		CommandBuilder(registry, "animation.getState", "Get an animator's state")
			.Summary("Returns a playing Animator's current and next state, normalized time and parameter values.")
			.Params(Schema::Object().Required("entity", Schema::Ref("EntityRef")))
			.Result(Schema::Object()
					.Required("state", Schema::String())
					.Required("nextState", Schema::String())
					.Required("normalizedTime", Schema::Number())
					.Required("inTransition", Schema::Boolean())
					.Required("parameters", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::ReadOnly)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue, ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<AnimatorCall> call = ResolveAnimator(context, params["entity"], true);
			if (!call)
				return call.GetError();
			Result<std::string> state = call->System->GetCurrentState(call->Animator);
			if (state.IsError())
				return AnimatorError(state.GetError());
			const AnimatorStateMachine& machine = *call->System->GetStateMachine(call->Animator);
			Json parameters = Json::object();
			for (const AnimatorStateMachine::ParameterInfo& parameter : machine.GetParameters())
			{
				switch (parameter.Type)
				{
					case AnimatorParameterType::Float: parameters[parameter.Name] = parameter.Value; break;
					case AnimatorParameterType::Int: parameters[parameter.Name] = static_cast<int64_t>(parameter.Value); break;
					default: parameters[parameter.Name] = parameter.Value != 0.0; break;
				}
			}
			return Json{ { "state", *state }, { "nextState", machine.GetStateName(machine.GetNextState()) }, { "normalizedTime", machine.GetNormalizedTime() },
				{ "inTransition", machine.IsInTransition() }, { "parameters", std::move(parameters) } };
		});

		CommandBuilder(registry, "animation.preview", "Preview an animator state")
			.Summary("Poses an Animator in edit mode with one of its controller's states (playing or at a time) without changing the scene; stop ends it.")
			.Description("The preview writes only the bones' cached world matrices: the scene, its files and the undo history stay as they are, "
						 "and the pose disappears with the preview (also on play, or when the entity goes away). Scene and Game views and screenshots show it.")
			.Params(Schema::Object()
					.Property("entity", Schema::Ref("EntityRef"))
					.Property("state", Schema::String().Description("Default: the controller's default state."))
					.Property("time", Schema::Number().Range(0.0, 1.0e6).Description("Seconds into the state (its speed applies)."))
					.Property("playing", Schema::Boolean().Description("Advance the time with the editor's frames."))
					.Property("stop", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("active", Schema::Boolean()).Property("entity", Schema::Ref("EntityInfo")).Property("state", Schema::String()).Property("time", Schema::Number()).Property("length", Schema::Number()).Property("playing", Schema::Boolean()))
			.Flags(CommandFlags::None)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
			.Example("Show the walk cycle halfway", Json::parse(R"({"entity":"Hero","state":"Walk","time":0.5})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			if (context.GetBool("stop"))
			{
				editor.SetAnimationPreview(std::nullopt);
				return Json{ { "active", false } };
			}
			if (!context.Has("entity"))
				return CommandError::Make(ErrorCode::InvalidValue, "Name the entity with the Animator to preview (or pass \"stop\": true)");
			Expected<AnimatorCall> call = ResolveAnimator(context, params["entity"], false);
			if (!call)
				return call.GetError();
			AnimationPreviewState preview;
			if (const std::optional<AnimationPreviewState>& current = editor.GetAnimationPreview(); current && current->Entity == call->Animator.GetUUID())
				preview = *current;
			preview.Entity = call->Animator.GetUUID();
			if (context.Has("state"))
				preview.State = context.GetString("state");
			if (context.Has("time"))
				preview.Time = static_cast<float>(context.GetNumber("time"));
			if (context.Has("playing"))
				preview.Playing = context.GetBool("playing");
			Result<float> length = AnimationPreview::GetStateLength(call->Animator, preview.State);
			if (length.IsError())
				return AnimatorError(length.GetError());
			editor.SetAnimationPreview(preview);
			return Json{ { "active", true }, { "entity", CommandContext::EntityInfo(call->Animator) }, { "state", preview.State }, { "time", preview.Time }, { "length", *length }, { "playing", preview.Playing } };
		});
	}

}
