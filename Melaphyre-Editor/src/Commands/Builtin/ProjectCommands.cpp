#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

namespace Melaphyre::BuiltinCommands {

	namespace {

		Json ProjectInfo(CommandContext& context)
		{
			EditorContext& editor = context.GetEditor();
			const Ref<Project>& project = editor.GetProject();
			Json info = Json::object();
			info["name"] = project->GetSettings().Name;
			info["path"] = AssetPath::ToGenericUTF8(project->GetProjectDirectory());
			info["projectFile"] = AssetPath::ToGenericUTF8(project->GetProjectFile());
			const std::string startScene = AssetPath::ToGenericUTF8(project->GetSettings().StartScene);
			Json start = nullptr;
			if (!startScene.empty())
			{
				if (Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference(startScene, AssetType::Scene); handle.IsOk())
					start = context.AssetInfo(*handle);
			}
			info["startScene"] = std::move(start);
			info["openScene"] = MakeSceneInfo(context);
			info["assetCount"] = AssetManager::GetActive().GetRegistry().GetRecordCount();
			Json recovery = Json::array();
			for (const RecoveryFile& file : editor.ListRecoveryFiles())
				recovery.push_back(Json{ { "scene", file.Scene }, { "file", file.File }, { "savedAt", file.SavedAt } });
			info["recovery"] = std::move(recovery);
			return info;
		}

		Schema ProjectInfoSchema()
		{
			return Schema::Object()
				.Required("name", Schema::String())
				.Required("path", Schema::String().Description("Absolute project folder, '/' separators."))
				.Required("projectFile", Schema::String())
				.Required("startScene", Schema::Ref("AssetInfo").Nullable())
				.Required("openScene", Schema::Ref("SceneInfo"))
				.Required("assetCount", Schema::Integer().Description("Registered source files."))
				.Required("recovery", Schema::Array(Schema::Object().Required("scene", Schema::String()).Required("file", Schema::String()).Required("savedAt", Schema::String())).Description("Unsaved scenes kept by a forced quit; see project.recover."));
		}

		// --- Project settings as JSON ---------------------------------------------------------------

		Json SettingsToJson(const ProjectSettings& settings)
		{
			Json json = Json::object();
			json["Project"] = Json{ { "Name", settings.Name }, { "Version", settings.Version }, { "StartScene", AssetPath::ToGenericUTF8(settings.StartScene) }, { "AssetDirectory", AssetPath::ToGenericUTF8(settings.AssetDirectory) } };
			json["Player"] = Json{ { "WindowTitle", settings.Player.WindowTitle },
				{ "Width", settings.Player.Width },
				{ "Height", settings.Player.Height },
				{ "Fullscreen", settings.Player.Fullscreen },
				{ "VSync", settings.Player.VSync },
				{ "Resizable", settings.Player.Resizable },
				{ "HeadlessFrameRate", settings.Player.HeadlessFrameRate } };
			Json physics = Json::object();
			physics["Gravity"] = Json::array({ JsonUtils::Number(settings.Physics.Gravity.x), JsonUtils::Number(settings.Physics.Gravity.y), JsonUtils::Number(settings.Physics.Gravity.z) });
			physics["FixedTimestep"] = JsonUtils::Number(settings.Physics.FixedTimestep);
			physics["Layers"] = settings.Physics.LayerNames;
			Json ignored = Json::array();
			for (uint32_t a = 0; a < PhysicsLayerCount; a++)
			{
				for (uint32_t b = a; b < PhysicsLayerCount; b++)
				{
					if (!settings.Physics.LayersCollide(a, b))
						ignored.push_back(Json::array({ a, b }));
				}
			}
			physics["IgnoredCollisions"] = std::move(ignored);
			json["Physics"] = std::move(physics);
			json["Scripting"] = Json{ { "MemoryLimitMB", settings.Scripting.MemoryLimitMB },
				{ "InstructionBudget", settings.Scripting.InstructionBudget },
				{ "DefinitionBudget", settings.Scripting.DefinitionBudget } };
			const NetworkSettings& network = settings.Network;
			json["Network"] = Json{ { "Port", network.Port },
				{ "BindAddress", network.BindAddress },
				{ "MaxClients", network.MaxClients },
				{ "TickRate", network.TickRate },
				{ "SendRate", network.SendRate },
				{ "InterpolationDelay", JsonUtils::Number(network.InterpolationDelay) },
				{ "Timeout", network.Timeout },
				{ "MaxMessageSize", network.MaxMessageSize },
				{ "MaxMessagesPerSecond", network.MaxMessagesPerSecond } };
			json["Input"] = ValueToJson(settings.Input.ToValue());
			json["Audio"] = ValueToJson(settings.Audio.ToValue());
			json["Rendering"] = Json{ { "Instancing", settings.Rendering.Instancing },
				{ "LODBias", JsonUtils::Number(settings.Rendering.LODBias) },
				{ "MaximumLODLevel", settings.Rendering.MaximumLODLevel } };
			json["Assets"] = Json{ { "TextureCompression", std::string(TextureCompressionQualityToString(settings.Assets.TextureCompression)) },
				{ "MaxTextureSize", settings.Assets.MaxTextureSize } };
			json["Tags"] = settings.Tags;
			return json;
		}

		// A member or null (const operator[] must not be used on missing keys).
		const Json& Member(const Json& object, std::string_view key)
		{
			static const Json s_Null;
			const Json* value = JsonUtils::Find(object, key);
			return value ? *value : s_Null;
		}

		CommandError UnknownKey(std::string_view section, std::string_view key, const std::vector<std::string>& allowed)
		{
			const std::vector<std::string> close = Suggestions::Find(key, allowed, 2);
			const std::string where = section.empty() ? std::string(key) : fmt::format("{}.{}", section, key);
			return CommandError::Make(ErrorCode::FieldNotFound, fmt::format("There is no project setting '{}'", where), close.empty() ? fmt::format("Settings here: {}", Suggestions::Join(allowed)) : fmt::format("Did you mean {}?", Suggestions::Join(close)))
				.WithData("field", where)
				.WithData("suggestions", close);
		}

		CommandError BadValue(std::string_view field, std::string reason)
		{
			return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: {}", field, reason)).WithData("field", std::string(field)).WithData("reason", std::move(reason));
		}

		std::optional<CommandError> CheckKeys(const Json& object, std::string_view section, const std::vector<std::string>& allowed)
		{
			if (!object.is_object())
				return BadValue(section, "expected an object");
			for (const auto& [key, value] : object.items())
			{
				if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
					return UnknownKey(section, key, allowed);
			}
			return std::nullopt;
		}

		// Reads the whole settings document (current settings with the patch merged in).
		Expected<ProjectSettings> SettingsFromJson(CommandContext& context, const Json& json, const ProjectSettings& current)
		{
			if (std::optional<CommandError> keys = CheckKeys(json, "", { "Project", "Player", "Physics", "Scripting", "Network", "Input", "Audio", "Rendering", "Assets", "Tags" }))
				return *keys;
			ProjectSettings settings = current;

			const Json& project = Member(json, "Project");
			if (std::optional<CommandError> keys = CheckKeys(project, "Project", { "Name", "Version", "StartScene", "AssetDirectory" }))
				return *keys;
			if (!Member(project, "Name").is_string() || Member(project, "Name").get<std::string>().empty() || Member(project, "Name").get<std::string>().find_first_of("/\\:*?\"<>|") != std::string::npos)
				return BadValue("Project.Name", "expected a non-empty name without / \\ : * ? \" < > |");
			settings.Name = Member(project, "Name").get<std::string>();
			if (!Member(project, "Version").is_string() || !ProjectSettings::IsValidVersion(Member(project, "Version").get<std::string>()))
				return BadValue("Project.Version", fmt::format("expected 1 to {} characters without control characters, for example \"1.2.0\"", ProjectSettings::MaxVersionLength));
			settings.Version = Member(project, "Version").get<std::string>();
			if (!Member(project, "AssetDirectory").is_string() || Member(project, "AssetDirectory").get<std::string>() != AssetPath::ToGenericUTF8(current.AssetDirectory))
				return CommandError::Make(ErrorCode::ReadOnly, "Project.AssetDirectory cannot be changed by the editor").WithData("target", "Project.AssetDirectory");
			if (!Member(project, "StartScene").is_string())
				return BadValue("Project.StartScene", "expected a scene path or \"\"");
			const std::string startScene = Member(project, "StartScene").get<std::string>();
			if (!startScene.empty() && startScene != AssetPath::ToGenericUTF8(current.StartScene))
			{
				Expected<AssetHandle> scene = context.ResolveAsset(Json(startScene), AssetType::Scene);
				if (!scene)
					return scene.GetError();
			}
			settings.StartScene = startScene;

			const Json& player = Member(json, "Player");
			if (std::optional<CommandError> keys = CheckKeys(player, "Player", { "WindowTitle", "Width", "Height", "Fullscreen", "VSync", "Resizable", "HeadlessFrameRate" }))
				return *keys;
			if (!Member(player, "WindowTitle").is_string())
				return BadValue("Player.WindowTitle", "expected a string");
			settings.Player.WindowTitle = Member(player, "WindowTitle").get<std::string>();
			for (const char* key : { "Width", "Height" })
			{
				const std::optional<int64_t> size = JsonUtils::GetInteger(player, key);
				if (!size || *size < 1 || *size > 16384)
					return BadValue(fmt::format("Player.{}", key), "expected a whole number of pixels from 1 to 16384");
				(std::string_view(key) == "Width" ? settings.Player.Width : settings.Player.Height) = static_cast<uint32_t>(*size);
			}
			for (const char* key : { "Fullscreen", "VSync", "Resizable" })
			{
				if (!Member(player, key).is_boolean())
					return BadValue(fmt::format("Player.{}", key), "expected true or false");
			}
			settings.Player.Fullscreen = Member(player, "Fullscreen").get<bool>();
			settings.Player.VSync = Member(player, "VSync").get<bool>();
			settings.Player.Resizable = Member(player, "Resizable").get<bool>();
			const std::optional<int64_t> headlessFrameRate = JsonUtils::GetInteger(player, "HeadlessFrameRate");
			if (!headlessFrameRate || *headlessFrameRate < 0 || *headlessFrameRate > static_cast<int64_t>(MaxFrameRate))
				return BadValue("Player.HeadlessFrameRate", fmt::format("expected a whole number of frames per second from 0 (as fast as possible) to {}", MaxFrameRate));
			settings.Player.HeadlessFrameRate = static_cast<uint32_t>(*headlessFrameRate);

			const Json& physics = Member(json, "Physics");
			if (std::optional<CommandError> keys = CheckKeys(physics, "Physics", { "Gravity", "FixedTimestep", "Layers", "IgnoredCollisions" }))
				return *keys;
			const Json& gravity = Member(physics, "Gravity");
			if (!gravity.is_array() || gravity.size() != 3 || !std::all_of(gravity.begin(), gravity.end(), [](const Json& value) { return value.is_number() && std::isfinite(value.get<double>()) && std::abs(value.get<double>()) < 1.0e6; }))
				return BadValue("Physics.Gravity", "expected [x, y, z] (finite numbers)");
			settings.Physics.Gravity = { gravity[0].get<float>(), gravity[1].get<float>(), gravity[2].get<float>() };
			const std::optional<double> timestep = JsonUtils::GetNumber(physics, "FixedTimestep");
			if (!timestep || !(*timestep > 0.0 && *timestep <= 1.0))
				return BadValue("Physics.FixedTimestep", "expected seconds in (0, 1], for example 0.0166667 (60 Hz)");
			settings.Physics.FixedTimestep = static_cast<float>(*timestep);
			const Json& layers = Member(physics, "Layers");
			if (!layers.is_array() || layers.size() > PhysicsLayerCount || !std::all_of(layers.begin(), layers.end(), [](const Json& value) { return value.is_string(); }))
				return BadValue("Physics.Layers", fmt::format("expected an array of at most {} layer names (\"\" for unused layers)", PhysicsLayerCount));
			settings.Physics.LayerNames.fill(std::string());
			for (size_t i = 0; i < layers.size(); i++)
				settings.Physics.LayerNames[i] = layers[i].get<std::string>();
			const Json& ignored = Member(physics, "IgnoredCollisions");
			if (!ignored.is_array())
				return BadValue("Physics.IgnoredCollisions", "expected an array of [layerA, layerB] pairs");
			settings.Physics.CollisionMasks.fill(0xFFFFFFFFu);
			for (const Json& pair : ignored)
			{
				const bool valid = pair.is_array() && pair.size() == 2 && pair[0].is_number_unsigned() && pair[1].is_number_unsigned() && pair[0].get<uint64_t>() < PhysicsLayerCount && pair[1].get<uint64_t>() < PhysicsLayerCount;
				if (!valid)
					return BadValue("Physics.IgnoredCollisions", fmt::format("{} is not a pair of layer indices (0-{})", JsonUtils::Dump(pair), PhysicsLayerCount - 1));
				settings.Physics.SetLayersCollide(pair[0].get<uint32_t>(), pair[1].get<uint32_t>(), false);
			}

			const Json& scripting = Member(json, "Scripting");
			if (std::optional<CommandError> keys = CheckKeys(scripting, "Scripting", { "MemoryLimitMB", "InstructionBudget", "DefinitionBudget" }))
				return *keys;
			const std::optional<int64_t> memoryLimit = JsonUtils::GetInteger(scripting, "MemoryLimitMB");
			if (!memoryLimit || *memoryLimit < 0 || *memoryLimit > static_cast<int64_t>(MaxScriptMemoryLimitMB))
				return BadValue("Scripting.MemoryLimitMB", fmt::format("expected a whole number of MiB from 0 (unlimited) to {}", MaxScriptMemoryLimitMB));
			settings.Scripting.MemoryLimitMB = static_cast<uint32_t>(*memoryLimit);
			for (const char* key : { "InstructionBudget", "DefinitionBudget" })
			{
				const std::optional<int64_t> budget = JsonUtils::GetInteger(scripting, key);
				if (!budget || *budget < 0)
					return BadValue(fmt::format("Scripting.{}", key), "expected a whole number of Lua instructions (0 = unlimited)");
				(std::string_view(key) == "InstructionBudget" ? settings.Scripting.InstructionBudget : settings.Scripting.DefinitionBudget) = static_cast<uint64_t>(*budget);
			}

			const Json& network = Member(json, "Network");
			if (std::optional<CommandError> keys = CheckKeys(network, "Network", { "Port", "BindAddress", "MaxClients", "TickRate", "SendRate", "InterpolationDelay", "Timeout", "MaxMessageSize", "MaxMessagesPerSecond" }))
				return *keys;
			NetworkSettings& networkSettings = settings.Network;
			const std::pair<const char*, uint32_t*> counts[] = { { "Port", &networkSettings.Port },
				{ "MaxClients", &networkSettings.MaxClients },
				{ "TickRate", &networkSettings.TickRate },
				{ "SendRate", &networkSettings.SendRate },
				{ "Timeout", &networkSettings.Timeout },
				{ "MaxMessageSize", &networkSettings.MaxMessageSize },
				{ "MaxMessagesPerSecond", &networkSettings.MaxMessagesPerSecond } };
			for (const auto& [key, target] : counts)
			{
				const std::optional<int64_t> count = JsonUtils::GetInteger(network, key);
				if (!count || *count < 0 || *count > static_cast<int64_t>(UINT32_MAX))
					return BadValue(fmt::format("Network.{}", key), "expected a whole number");
				*target = static_cast<uint32_t>(*count);
			}
			if (!Member(network, "BindAddress").is_string())
				return BadValue("Network.BindAddress", "expected an IPv4 address such as \"127.0.0.1\" (this machine) or \"0.0.0.0\" (every network)");
			networkSettings.BindAddress = Member(network, "BindAddress").get<std::string>();
			const std::optional<double> delay = JsonUtils::GetNumber(network, "InterpolationDelay");
			if (!delay || !std::isfinite(*delay))
				return BadValue("Network.InterpolationDelay", "expected seconds, for example 0.1");
			networkSettings.InterpolationDelay = static_cast<float>(*delay);
			if (Result<void> valid = networkSettings.Validate(); valid.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, valid.GetError()).WithData("field", std::string("Network"));

			// Input: the action maps (Docs/Design/InputActions.md §2); a removed section restores the defaults.
			const Json& input = Member(json, "Input");
			if (input.is_null())
				settings.Input = InputActionSettings::MakeDefault();
			else
			{
				Result<Value> value = ValueFromJson(input);
				if (value.IsError())
					return BadValue("Input", value.GetError());
				Result<InputActionSettings> actions = InputActionSettings::FromValue(*value);
				if (actions.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, actions.GetError()).WithData("field", std::string("Input"));
				settings.Input = std::move(actions).GetValue();
			}

			// Audio: the mixer's buses (Docs/Design/AudioMixer.md §2); a removed section restores the defaults.
			const Json& audio = Member(json, "Audio");
			if (audio.is_null())
				settings.Audio = AudioMixerSettings::MakeDefault();
			else
			{
				Result<Value> value = ValueFromJson(audio);
				if (value.IsError())
					return BadValue("Audio", value.GetError());
				Result<AudioMixerSettings> mixer = AudioMixerSettings::FromValue(*value);
				if (mixer.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, mixer.GetError()).WithData("field", std::string("Audio"));
				settings.Audio = std::move(mixer).GetValue();
			}

			const Json& rendering = Member(json, "Rendering");
			if (std::optional<CommandError> keys = CheckKeys(rendering, "Rendering", { "Instancing", "LODBias", "MaximumLODLevel" }))
				return *keys;
			if (!Member(rendering, "Instancing").is_boolean())
				return BadValue("Rendering.Instancing", "expected true or false");
			settings.Rendering.Instancing = Member(rendering, "Instancing").get<bool>();
			const std::optional<double> bias = JsonUtils::GetNumber(rendering, "LODBias");
			if (!bias || !std::isfinite(*bias) || *bias < RenderingSettings::MinLODBias || *bias > RenderingSettings::MaxLODBias)
				return BadValue("Rendering.LODBias", fmt::format("expected a number from {} to {} (1: LOD groups switch at their thresholds)", RenderingSettings::MinLODBias, RenderingSettings::MaxLODBias));
			settings.Rendering.LODBias = static_cast<float>(*bias);
			const std::optional<int64_t> level = JsonUtils::GetInteger(rendering, "MaximumLODLevel");
			if (!level || *level < 0 || *level > static_cast<int64_t>(RenderingSettings::MaxLODLevel))
				return BadValue("Rendering.MaximumLODLevel", fmt::format("expected a whole number from 0 (every level) to {}", RenderingSettings::MaxLODLevel));
			settings.Rendering.MaximumLODLevel = static_cast<uint32_t>(*level);

			const Json& assets = Member(json, "Assets");
			if (std::optional<CommandError> keys = CheckKeys(assets, "Assets", { "TextureCompression", "MaxTextureSize" }))
				return *keys;
			const std::string compression = JsonUtils::GetString(assets, "TextureCompression").value_or(std::string());
			settings.Assets.TextureCompression = TextureCompressionQualityFromString(compression);
			if (TextureCompressionQualityToString(settings.Assets.TextureCompression) != compression)
				return BadValue("Assets.TextureCompression", "expected None, Fast, Normal or High");
			const std::optional<int64_t> textureSize = JsonUtils::GetInteger(assets, "MaxTextureSize");
			settings.Assets.MaxTextureSize = textureSize && *textureSize > 0 && *textureSize <= ImportDefaults::MaxTextureSizeLimit ? static_cast<uint32_t>(*textureSize) : 0;
			if (settings.Assets.Validate().IsError())
				return BadValue("Assets.MaxTextureSize", fmt::format("expected a power of two from {} to {}", ImportDefaults::MinTextureSize, ImportDefaults::MaxTextureSizeLimit));

			const Json& tags = Member(json, "Tags");
			if (!tags.is_array())
				return BadValue("Tags", "expected an array of tag names");
			settings.Tags.clear();
			for (const Json& tag : tags)
			{
				if (!tag.is_string() || tag.get<std::string>().empty())
					return BadValue("Tags", "tags are non-empty strings");
				if (std::find(settings.Tags.begin(), settings.Tags.end(), tag.get<std::string>()) == settings.Tags.end())
					settings.Tags.push_back(tag.get<std::string>());
			}
			if (std::find(settings.Tags.begin(), settings.Tags.end(), "Untagged") == settings.Tags.end())
				settings.Tags.insert(settings.Tags.begin(), "Untagged");
			return settings;
		}

		Json Section(const Json& settings, const std::string& section)
		{
			if (section.empty())
				return settings;
			return Json{ { section, settings[section] } };
		}

		std::filesystem::path ResolveCommandPath(const std::string& text)
		{
			std::filesystem::path path = FileSystem::FromUTF8(text);
			std::error_code error;
			std::filesystem::path absolute = std::filesystem::absolute(path, error);
			return error ? path : absolute.lexically_normal();
		}

	}

	void RegisterProjectCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "project.info", "Project information")
			.Summary("Returns the open project's name, folder, start scene, open scene, asset count and recovery files.")
			.Result(ProjectInfoSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Errors({ ErrorCode::NoProject })
			.Handler([](CommandContext& context, const Json&) -> CommandResult { return ProjectInfo(context); });

		CommandBuilder(registry, "project.create", "Create a project")
			.Summary("Creates a project folder from a template and opens it.")
			.Description("The folder must be new or empty. Templates: `3DStarter` (default) has `Assets/Scenes/Main.scene` with a camera, a directional light, a sky light and post-processing; `3DPlatformer` a small level to play, with scripts to build on (`PlatformerCharacter.lua` moves any character with a CharacterController); `Empty` has an empty main scene. Either way the main scene is the start scene and is opened. A `.gitignore` excludes `Library/`.")
			.Params(Schema::Object()
					.Required("path", Schema::String().MinLength(1).Description("Project folder: absolute, or relative to the editor's working directory."))
					.Property("name", Schema::String().MinLength(1).MaxLength(128).Description("Project name. Default: the folder name."))
					.Property("template", Schema::Enum(GetProjectTemplateNames()).Default("3DStarter"))
					.Property("unsavedChanges", UnsavedChangesParam()))
			.Result(ProjectInfoSchema())
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AlreadyExists, ErrorCode::IoError, ErrorCode::UnsavedChanges })
			.Example("A new 3D project", Json{ { "path", "C:/Games/Tetris" }, { "name", "Tetris" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			if (std::optional<CommandError> unsaved = editor.ResolveUnsavedChanges(ParseUnsavedChanges(context.GetString("unsavedChanges"))))
				return *unsaved;
			std::filesystem::path directory = ResolveCommandPath(context.GetString("path"));
			// "Games/Tetris/" has an empty file name: name the project after the folder itself.
			if (!directory.has_filename() && directory.has_parent_path())
				directory = directory.parent_path();
			std::string name = context.GetString("name");
			if (name.empty())
				name = FileSystem::ToUTF8(directory.filename());
			const ProjectTemplate projectTemplate = ProjectTemplateFromString(context.GetString("template")).value_or(ProjectTemplate::Starter3D);
			if (std::optional<CommandError> created = editor.CreateProject(directory, name, projectTemplate))
				return *created;
			return ProjectInfo(context);
		});

		CommandBuilder(registry, "project.open", "Open a project")
			.Summary("Opens a project (its folder or .mproj file) and its start scene.")
			.Params(Schema::Object()
					.Required("path", Schema::String().MinLength(1).Description("Project folder or .mproj file: absolute, or relative to the editor's working directory."))
					.Property("unsavedChanges", UnsavedChangesParam()))
			.Result(ProjectInfoSchema())
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::InvalidFile, ErrorCode::UnsavedChanges })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			if (std::optional<CommandError> unsaved = editor.ResolveUnsavedChanges(ParseUnsavedChanges(context.GetString("unsavedChanges"))))
				return *unsaved;
			if (std::optional<CommandError> opened = editor.OpenProject(ResolveCommandPath(context.GetString("path"))))
				return *opened;
			return ProjectInfo(context);
		});

		CommandBuilder(registry, "project.save", "Save the project")
			.Summary("Saves the open scene (when it has a path) and the project settings file.")
			.Result(Schema::Object().Required("scenes", Schema::Array(Schema::String())).Required("projectFile", Schema::String()))
			.Flags(CommandFlags::RequiresProject | CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::IoError, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			Json scenes = Json::array();
			if (!editor.GetScenePath().empty())
			{
				if (std::optional<CommandError> saved = editor.SaveScene({}))
					return *saved;
				scenes.push_back(editor.GetScenePath());
			}
			else if (editor.IsSceneDirty())
				return CommandError::Make(ErrorCode::InvalidValue, "The open scene has never been saved", "Call scene.save {\"path\": \"Assets/Scenes/<Name>.scene\"} first.");
			if (std::optional<CommandError> saved = editor.SaveProjectSettings())
				return *saved;
			return Json{ { "scenes", std::move(scenes) }, { "projectFile", AssetPath::ToGenericUTF8(editor.GetProject()->GetProjectFile()) } };
		});

		CommandBuilder(registry, "project.getSettings", "Get project settings")
			.Summary("Returns the project settings (Project, Player, Physics, Scripting, Network, Input, Audio, Rendering, Assets, Tags) as stored in the .mproj file.")
			.Description("Keys are PascalCase like the file. `Player.HeadlessFrameRate` paces headless runs when no script sets `Application.targetFrameRate` (0 = unpaced). `Physics.Layers`: the 32 layer names (\"\" = unused); `Physics.IgnoredCollisions`: the layer pairs that do not collide. `Scripting` holds the limits of the game's Lua states: `MemoryLimitMB` per state, `InstructionBudget` per engine-to-Lua call, `DefinitionBudget` for a script file's top level (0 = unlimited; 0 for `DefinitionBudget` = the instruction budget). `Network` holds the defaults and limits of multiplayer sessions (Docs/Design/Networking.md §8.4); `BindAddress` is the IPv4 address servers listen on, times are in seconds and sizes in bytes. `Input` holds the input action maps (Docs/Design/InputActions.md): `{\"Maps\": [{\"Name\", \"Enabled\", \"Actions\": [{\"Name\", \"Type\": \"Button\"|\"Value\"|\"Vector2\", \"Bindings\": [{\"Path\": \"Keyboard/Space\"} or {\"Composite\": \"Axis\", \"Negative\", \"Positive\"} or {\"Composite\": \"Vector2\", \"Up\", \"Down\", \"Left\", \"Right\"}, optional \"Modifier\", \"DeadZone\", \"Scale\"]}]}]}`; the inputActions.* commands edit one action at a time. `Audio` holds the mixer's buses (Docs/Design/AudioMixer.md); the audio.* commands edit one bus at a time. `Rendering`: `Instancing`, `LODBias` (0.01 to 100), `MaximumLODLevel` (0 to 7). `Assets` holds what every imported texture follows: `TextureCompression` (None, Fast, Normal, High: textures whose own Compression is Project) and `MaxTextureSize` (a power of two, 32 to 16384).")
			.Params(Schema::Object().Property("section", Schema::Enum({ "Project", "Player", "Physics", "Scripting", "Network", "Input", "Audio", "Rendering", "Assets", "Tags" }).Description("Only this section.")))
			.Result(Schema::Object().Required("settings", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			return Json{ { "settings", Section(SettingsToJson(context.GetEditor().GetProject()->GetSettings()), context.GetString("section")) } };
		});

		CommandBuilder(registry, "project.setSettings", "Change project settings")
			.Summary("Changes project settings with a JSON merge patch and saves the .mproj file.")
			.Description("RFC 7386 merge patch: objects merge, arrays replace, null removes (and so restores the default where one exists). Example: `{\"Project\": {\"Version\": \"1.2.0\"}, \"Player\": {\"Width\": 800, \"Height\": 600}, \"Physics\": {\"Gravity\": [0, -20, 0]}, \"Tags\": [\"Untagged\", \"Player\", \"Enemy\"]}`. `Project.AssetDirectory` is read-only. `Scripting` limits apply to Lua states created afterwards (the next Play); `Rendering` applies at once; `Assets` imports the textures it affects again.")
			.Params(Schema::Object().Required("settings", Schema::Object().AnyProperties().MinProperties(1)))
			.Result(Schema::Object().Required("settings", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::FieldNotFound, ErrorCode::InvalidValue, ErrorCode::ReadOnly, ErrorCode::IoError })
			.Example("A 800x600 window and stronger gravity", Json::parse(R"({"settings":{"Player":{"Width":800,"Height":600},"Physics":{"Gravity":[0,-20,0]}}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			Project& project = *editor.GetProject();
			Json document = SettingsToJson(project.GetSettings());
			const Json defaults = SettingsToJson(ProjectSettings());
			Json patch = params["settings"];
				// null restores a default rather than removing a required key.
			for (auto& [section, values] : patch.items())
			{
				if (!values.is_object() || !defaults.contains(section))
					continue;
				for (auto& [key, value] : values.items())
				{
					if (value.is_null() && defaults[section].contains(key))
						value = defaults[section][key];
				}
			}
			JsonUtils::MergePatch(document, patch);
			Expected<ProjectSettings> settings = SettingsFromJson(context, document, project.GetSettings());
			if (!settings)
				return settings.GetError();
			context.TouchProjectSettings();
			project.GetSettings() = std::move(*settings);
			if (std::optional<CommandError> saved = editor.SaveProjectSettings())
				return *saved;
			editor.OnProjectSettingsChanged();
			return Json{ { "settings", SettingsToJson(project.GetSettings()) } };
		});

		CommandBuilder(registry, "project.refresh", "Refresh assets")
			.Summary("Rescans the Assets folder for files changed outside the editor and imports them.")
			.Description("The editor also watches the folder; call this after copying many files in so the next commands see them at once.")
			.Result(Schema::Object()
					.Required("registered", Schema::Integer())
					.Required("createdMetas", Schema::Integer())
					.Required("skipped", Schema::Integer().Description("Files no importer handles."))
					.Required("failed", Schema::Integer()))
			.Flags(CommandFlags::RequiresProject | CommandFlags::Idempotent)
			.Errors({ ErrorCode::Unsupported })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorAssetManager* assets = context.GetEditor().GetAssetManager();
			if (!assets)
				return CommandError::Make(ErrorCode::Unsupported, "The project's assets are read-only");
			const AssetScanResult scan = assets->Scan();
			assets->Update();
			return Json{ { "registered", scan.Registered }, { "createdMetas", scan.CreatedMetas }, { "skipped", scan.Skipped }, { "failed", scan.Failed } };
		});

		CommandBuilder(registry, "project.recover", "Recover unsaved scenes")
			.Summary("Lists, restores or discards the recovery files a forced quit left in Library/Recovery.")
			.Description("`restore` opens the recovered scene as the edit scene (unsaved; save it with scene.save). `scene` selects one file by its scene path (\"\" for an untitled scene); default: the newest.")
			.Params(Schema::Object()
					.Required("action", Schema::Enum({ "list", "restore", "discard" }))
					.Property("scene", Schema::String().Description("Scene path of the recovery file to restore or discard."))
					.Property("unsavedChanges", UnsavedChangesParam()))
			.Result(Schema::Object()
					.Required("recovery", Schema::Array(Schema::Object().Required("scene", Schema::String()).Required("file", Schema::String()).Required("savedAt", Schema::String())))
					.Required("restored", Schema::String().Nullable()))
			.Flags(CommandFlags::RequiresProject | CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::InvalidFile })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			const std::string action = context.GetString("action");
			std::vector<RecoveryFile> files = editor.ListRecoveryFiles();
			Json restored = nullptr;
			if (action != "list")
			{
				const RecoveryFile* chosen = nullptr;
				for (const RecoveryFile& file : files)
				{
					const bool matches = !context.Has("scene") || file.Scene == context.GetString("scene");
					if (matches && (!chosen || file.SavedAt > chosen->SavedAt))
						chosen = &file;
				}
				if (!chosen)
					return CommandError::Make(ErrorCode::NotFound, context.Has("scene") ? fmt::format("There is no recovery file for '{}'", context.GetString("scene")) : std::string("There are no recovery files"))
						.WithData("kind", "recovery file");
				const RecoveryFile file = *chosen;
				if (action == "restore")
				{
					if (std::optional<CommandError> unsaved = editor.ResolveUnsavedChanges(ParseUnsavedChanges(context.GetString("unsavedChanges"))))
						return *unsaved;
					if (std::optional<CommandError> failed = editor.RestoreRecoveryFile(file))
						return *failed;
					restored = file.Scene;
				}
				else
					editor.DeleteRecoveryFile(file);
				files = editor.ListRecoveryFiles();
			}
			Json recovery = Json::array();
			for (const RecoveryFile& file : files)
				recovery.push_back(Json{ { "scene", file.Scene }, { "file", file.File }, { "savedAt", file.SavedAt } });
			return Json{ { "recovery", std::move(recovery) }, { "restored", std::move(restored) } };
		});
	}

}
