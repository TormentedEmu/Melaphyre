#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Core/GamepadCodes.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	namespace {

		std::vector<std::string> KeyNames()
		{
			std::vector<std::string> names;
			for (KeyCode key : AllKeyCodes)
				names.emplace_back(KeyCodeToString(key));
			return names;
		}

		std::vector<std::string> GamepadButtonNames()
		{
			std::vector<std::string> names;
			for (uint32_t i = 0; i < GamepadButtonCount; i++)
				names.emplace_back(GamepadButtonToString(static_cast<GamepadButton>(i)));
			return names;
		}

		std::vector<std::string> GamepadAxisNames()
		{
			std::vector<std::string> names;
			for (uint32_t i = 0; i < GamepadAxisCount; i++)
				names.emplace_back(GamepadAxisToString(static_cast<GamepadAxis>(i)));
			return names;
		}

		Schema NumberArray(uint64_t minimum, uint64_t maximum)
		{
			return Schema::Array(Schema::Number()).MinItems(minimum).MaxItems(maximum);
		}

	}

	void RegisterBuiltinCommands(CommandRegistry& registry)
	{
		using namespace BuiltinCommands;
		RegisterSchemaDefinitions();
		RegisterEditorCommands(registry);
		RegisterProjectCommands(registry);
		RegisterSceneCommands(registry);
		RegisterEntityCommands(registry);
		RegisterComponentCommands(registry);
		RegisterAssetCommands(registry);
		RegisterAssetPipelineCommands(registry);
		RegisterMaterialCommands(registry);
		RegisterAnimationCommands(registry);
		RegisterParticleCommands(registry);
		RegisterLODCommands(registry);
		RegisterPrefabCommands(registry);
		RegisterPlayCommands(registry);
		RegisterInputCommands(registry);
		RegisterInputActionCommands(registry);
		RegisterJointCommands(registry);
		RegisterAudioMixerCommands(registry);
		RegisterNavigationCommands(registry);
		RegisterLogCommands(registry);
		RegisterLuaCommands(registry);
		RegisterViewCommands(registry);
		RegisterHdriCommands(registry);
		RegisterBuildCommands(registry);
		RegisterEditorUiCommands(registry);
		RegisterUICommands(registry);
		RegisterNetworkCommands(registry);
		RegisterDebugCommands(registry);
		RegisterProfilerCommands(registry);
	}

	namespace BuiltinCommands {

		Schema Definition(std::string_view name)
		{
			const Json* definition = SchemaDefinitions::Find(name);
			MP_CORE_ASSERT(definition, "Unknown schema definition '{}'", name);
			return Schema::FromJson(definition ? *definition : Json::object());
		}

		std::optional<CommandError> AddComponentWithValues(Entity entity, const ComponentInfo& info, const ValueJson::FieldValues& values)
		{
			Scene& scene = *entity.GetScene();
			entt::registry& registry = scene.GetRegistry();
			const bool existed = info.Has(registry, entity.GetHandle());
			info.Add(registry, entity.GetHandle());
			std::optional<CommandError> applied = ValueJson::ApplyComponentValues(entity, info, values, existed);
			if (!existed)
				scene.NotifyComponentAdded(entity, info.TypeID);
			return applied;
		}

		namespace {

			Json TransformJson(const glm::vec3& position, const glm::vec3& euler, const glm::vec3& scale)
			{
				auto vector = [](const glm::vec3& value) { return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) }); };
				return Json{ { "position", vector(position) }, { "rotation", vector(euler) }, { "scale", vector(scale) } };
			}

		}

		Json WorldTransformToJson(Entity entity)
		{
			glm::vec3 translation(0.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			glm::vec3 scale(1.0f);
			Math::DecomposeTransform(entity.GetScene()->GetWorldTransform(entity), translation, rotation, scale);
			return TransformJson(translation, Math::QuatToEulerDegrees(rotation), scale);
		}

		Json LocalTransformToJson(Entity entity)
		{
			const TransformComponent& transform = entity.GetTransform();
			return TransformJson(transform.Translation, transform.GetRotationEuler(), transform.Scale);
		}

		Json MakeSceneInfo(CommandContext& context)
		{
			EditorContext& editor = context.GetEditor();
			const Scene& scene = editor.GetActiveScene();
			Json info = Json::object();
			info["name"] = editor.GetEditScene().GetName();
			info["path"] = editor.GetScenePath();
			info["asset"] = context.AssetInfo(editor.GetSceneHandle());
			info["dirty"] = editor.IsSceneDirty();
			info["runtime"] = editor.IsPlaying();
			info["entityCount"] = scene.GetEntityCount();
			info["rootCount"] = scene.GetRootEntities().size();
			return info;
		}

		Json MakePlayState(EditorContext& editor)
		{
			Json state = Json::object();
			state["state"] = std::string(PlayStateName(editor));
			state["frame"] = editor.GetPlayFrame();
			state["time"] = JsonUtils::Number(editor.GetPlayTime());
			state["deltaTime"] = JsonUtils::Number(editor.IsPlaying() ? editor.GetActiveScene().GetLastDeltaTime() : 0.0f);
			state["fixedTimestep"] = JsonUtils::Number(editor.GetFixedTimestep());
			return state;
		}

		UnsavedChangesPolicy ParseUnsavedChanges(std::string_view text)
		{
			if (text == "save")
				return UnsavedChangesPolicy::Save;
			if (text == "discard")
				return UnsavedChangesPolicy::Discard;
			return UnsavedChangesPolicy::Error;
		}

		Schema UnsavedChangesParam()
		{
			return Schema::Enum({ "error", "save", "discard" }).Default("error").Description("What to do when the open scene has unsaved changes: fail with UnsavedChanges (default), save them first, or discard them.");
		}

		void RegisterSchemaDefinitions()
		{
			if (SchemaDefinitions::Find("EntityRef"))
				return;

			// --- References and values --------------------------------------------------------
			SchemaDefinitions::Register("EntityRef", Schema::String().MinLength(1).MaxLength(1024).Description("Entity id as a decimal string (e.g. \"1795385630925148461\"), an absolute hierarchy path (\"/Level/Player\") or a unique entity name."));
			SchemaDefinitions::Register("AssetRef", Schema::String().MinLength(1).MaxLength(1024).Description("Asset handle as a decimal string, a project-relative path (\"Assets/Materials/Wood.mat\", sub-asset \"Assets/Models/Crate.glb#Mesh0\") or a built-in (\"Builtin/Cube\")."));
			SchemaDefinitions::Register("ProjectPath", Schema::String().MinLength(1).MaxLength(1024).Description("Project-relative path with '/' separators, e.g. \"Assets/Scenes/Main.scene\"."));
			SchemaDefinitions::Register("Vec2", NumberArray(2, 2).Description("[x, y]"));
			SchemaDefinitions::Register("Vec3", NumberArray(3, 3).Description("[x, y, z]"));
			SchemaDefinitions::Register("Euler", NumberArray(3, 4).Description("Rotation as Euler degrees [x, y, z] (applied X, then Y, then Z about fixed axes) or a quaternion [x, y, z, w]."));
			SchemaDefinitions::Register("Color", Schema::AnyOf({ NumberArray(3, 4), Schema::String().MinLength(7).MaxLength(9).Description("\"#RRGGBB\" or \"#RRGGBBAA\"") }).Description("[r, g, b] or [r, g, b, a] (0..1, sRGB-encoded like the inspector), or \"#RRGGBB\" / \"#RRGGBBAA\"."));
			SchemaDefinitions::Register("KeyName", Schema::Enum(KeyNames()).Description("Key name as in the Lua Key enum: \"A\"..\"Z\", \"D0\"..\"D9\", \"Space\", \"Enter\", \"Escape\", \"Left\", \"Right\", \"Up\", \"Down\", \"LeftShift\", \"F1\"..."));
			SchemaDefinitions::Register("MouseButtonName", Schema::Enum({ "Left", "Right", "Middle", "Button3", "Button4", "Button5", "Button6", "Button7" }));
			SchemaDefinitions::Register("GamepadButtonName", Schema::Enum(GamepadButtonNames()));
			SchemaDefinitions::Register("GamepadAxisName", Schema::Enum(GamepadAxisNames()));
			SchemaDefinitions::Register("AssetType", Schema::Enum({ "Scene", "Prefab", "Model", "StaticMesh", "Material", "Texture2D", "Sprite", "EnvironmentMap", "AudioClip", "LuaScript", "Font", "PluginAssembly", "Skeleton", "AnimationClip", "AnimatorController", "SurfaceShader", "Folder", "File" }).Description("Folder and File (a file no importer handles) appear in listings only."));

			// --- Results ----------------------------------------------------------------------
			SchemaDefinitions::Register("EntityInfo", Schema::Object().Required("id", Schema::String().Description("UUID as a decimal string; use it in later calls.")).Required("name", Schema::String()).Required("path", Schema::String().Description("Absolute hierarchy path, \"/Parent/Child\".")));
			SchemaDefinitions::Register("AssetInfo", Schema::Object().Required("handle", Schema::String().Nullable().Description("Asset handle as a decimal string; null for folders and files that are not assets.")).Required("path", Schema::String().Description("Project-relative path, or \"Builtin/<Name>\".")).Required("type", Schema::Ref("AssetType")));
			SchemaDefinitions::Register("Transform", Schema::Object().Required("position", Schema::Ref("Vec3")).Required("rotation", Schema::Ref("Vec3").Description("Euler degrees.")).Required("scale", Schema::Ref("Vec3")));
			SchemaDefinitions::Register("SceneInfo", Schema::Object().Required("name", Schema::String()).Required("path", Schema::String().Description("Project-relative path of the scene file; \"\" while it was never saved.")).Required("asset", Schema::Ref("AssetInfo").Nullable()).Required("dirty", Schema::Boolean().Description("Unsaved changes.")).Required("runtime", Schema::Boolean().Description("True while playing: commands act on the play-mode copy.")).Required("entityCount", Schema::Integer()).Required("rootCount", Schema::Integer()));
			SchemaDefinitions::Register("PlayEnd", Schema::Object().Required("reason", Schema::Enum({ "quit", "stopped" }).Description("quit: the game called Application.Quit.")).Required("exitCode", Schema::Integer().Description("Application.Quit's argument (0: success).")).Required("time", Schema::Number().Description("Game time at the end.")).Description("How play mode ended, when it did."));
			SchemaDefinitions::Register("PlayState", Schema::Object().Required("state", Schema::Enum({ "edit", "playing", "paused", "simulating", "simulatingPaused" })).Required("frame", Schema::Integer().Description("Frames run since play.start.")).Required("time", Schema::Number().Description("Scaled game time in seconds.")).Required("deltaTime", Schema::Number().Description("Length of the last frame in seconds.")).Property("fixedTimestep", Schema::Number()).Property("transient", Schema::Boolean()).Property("ended", Schema::Ref("PlayEnd")).Property("stopping", Schema::Boolean().Description("play.stop while the game was stopped in the Lua debugger: play ends as soon as the stopped scripts have ended (before the next command runs).")));
			SchemaDefinitions::Register("Selection", Schema::Object().Required("kind", Schema::Enum({ "none", "entities", "assets" })).Required("entities", Schema::Array(Schema::Ref("EntityInfo"))).Required("assets", Schema::Array(Schema::Ref("AssetInfo"))).Required("active", Schema::String().Nullable().Description("Id or handle of the active (last selected) item.")));
			SchemaDefinitions::Register("Image", Schema::Object().Required("mimeType", Schema::Enum({ "image/png", "image/jpeg" })).Required("width", Schema::Integer()).Required("height", Schema::Integer()).Property("data", Schema::String().ContentEncoding("base64").Description("The image bytes, when returnData is true.")).Property("path", Schema::String().Description("The written file, when a path was given.")));
		}

	}

}
