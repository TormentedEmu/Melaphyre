#include "Commands/Builtin/BuiltinCommands.h"

#include "Commands/ValueJson.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace Melaphyre::BuiltinCommands {

	namespace {

		struct TreeOptions
		{
			int64_t MaxDepth = -1; // -1: unlimited
			std::string Components = "names";
			size_t Limit = 2000;
			size_t Count = 0;
			bool Truncated = false;
		};

		Json ComponentNames(Entity entity)
		{
			Json names = Json::array();
			const entt::registry& registry = entity.GetScene()->GetRegistry();
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!info->HasFlag(ComponentFlags::Hidden) && info->IsSerialized() && info->Has(registry, entity.GetHandle()))
					names.push_back(info->Name);
			}
			return names;
		}

		constexpr int64_t MaxTreeLevels = 64;

		Json BuildNode(Entity entity, int64_t depth, TreeOptions& options)
		{
			options.Count++;
			Json node = CommandContext::EntityInfo(entity);
			node["active"] = entity.IsActive();
			if (options.Components == "names")
				node["components"] = ComponentNames(entity);
			else if (options.Components == "values")
				node["components"] = ValueJson::EntityComponentsToWire(entity);
			Json children = Json::array();
			const std::vector<Entity> childEntities = entity.GetChildren();
			// Never deeper than MaxTreeLevels, whatever was asked: the recursion (here and in the JSON
			// writer) must stay bounded for hierarchies loaded from any file.
			const int64_t maxDepth = options.MaxDepth < 0 ? MaxTreeLevels : std::min(options.MaxDepth, MaxTreeLevels);
			if (depth < maxDepth)
			{
				for (const Entity& child : childEntities)
				{
					if (options.Count >= options.Limit)
					{
						options.Truncated = true;
						break;
					}
					children.push_back(BuildNode(child, depth + 1, options));
				}
			}
			else if (!childEntities.empty())
				node["childCount"] = childEntities.size();
			node["children"] = std::move(children);
			return node;
		}

		Schema EntityNodeSchema()
		{
			return Schema::Object()
				.Required("id", Schema::String())
				.Required("name", Schema::String())
				.Required("path", Schema::String())
				.Required("active", Schema::Boolean())
				.Property("components", Schema::AnyOf({ Schema::Array(Schema::String()), Schema::Object().AnyProperties() }).Description("Names, or { Component: { Field: value } } with components: \"values\"."))
				.Property("childCount", Schema::Integer().Description("Children not listed because of depth."))
				.Required("children", Schema::Array(Schema::Object().AnyProperties()).Description("EntityNode[]"));
		}

	}

	void RegisterSceneCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "scene.info", "Scene information")
			.Summary("Returns the open scene's name, path, dirty state and entity counts.")
			.Result(Definition("SceneInfo"))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult { return MakeSceneInfo(context); });

		CommandBuilder(registry, "scene.new", "New scene")
			.Summary("Replaces the open scene with a new, unsaved one (Basic: camera, light, sky, post-processing).")
			.Description("Clears the undo history. Save it with scene.save {\"path\": ...}.")
			.Params(Schema::Object()
					.Property("template", Schema::Enum({ "Basic", "Empty" }).Default("Basic"))
					.Property("unsavedChanges", UnsavedChangesParam()))
			.Result(Definition("SceneInfo"))
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::UnsavedChanges })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			if (std::optional<CommandError> unsaved = editor.ResolveUnsavedChanges(ParseUnsavedChanges(context.GetString("unsavedChanges"))))
				return *unsaved;
			editor.NewScene(context.GetString("template") == "Empty" ? SceneTemplate::Empty : SceneTemplate::Basic);
			return MakeSceneInfo(context);
		});

		CommandBuilder(registry, "scene.open", "Open a scene")
			.Summary("Opens a scene asset as the edit scene.")
			.Description("Clears the undo history.")
			.Params(Schema::Object()
					.Required("scene", Schema::Ref("AssetRef").Description("The scene, e.g. \"Assets/Scenes/Level1.scene\"."))
					.Property("unsavedChanges", UnsavedChangesParam()))
			.Result(Definition("SceneInfo"))
			.Flags(CommandFlags::NonTransactional | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::InvalidFile, ErrorCode::UnsavedChanges })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			Expected<AssetHandle> scene = context.ResolveAsset(params["scene"], AssetType::Scene);
			if (!scene)
				return scene.GetError();
			if (std::optional<CommandError> unsaved = editor.ResolveUnsavedChanges(ParseUnsavedChanges(context.GetString("unsavedChanges"))))
				return *unsaved;
			if (std::optional<CommandError> opened = editor.OpenScene(*scene))
				return *opened;
			return MakeSceneInfo(context);
		});

		CommandBuilder(registry, "scene.save", "Save the scene")
			.Summary("Saves the open scene to its file, or to `path` (Save As, required for a new scene).")
			.Description("The path is project-relative inside Assets (\".scene\" is appended when missing). With `overwrite: false` an existing different file is not replaced. Nothing is saved automatically: call this after changes you want to keep.")
			.Params(Schema::Object()
					.Property("path", Schema::Ref("ProjectPath").Description("Save As target, e.g. \"Assets/Scenes/Main.scene\"."))
					.Property("overwrite", Schema::Boolean().Default(true)))
			.Result(Schema::Object().Required("asset", Schema::Ref("AssetInfo")))
			.Flags(CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AlreadyExists, ErrorCode::PathOutsideProject, ErrorCode::PathOutsideAssets, ErrorCode::ProtectedPath, ErrorCode::IoError, ErrorCode::InvalidValue })
			.Example("Save a new scene", Json{ { "path", "Assets/Scenes/Main.scene" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			std::string path;
			if (context.Has("path"))
			{
				Expected<std::string> resolved = context.ResolveProjectPath(context.GetString("path"));
				if (!resolved)
					return resolved.GetError();
				path = *resolved;
				if (!path.ends_with(".scene"))
					path += ".scene";
				const bool exists = AssetManager::GetActive().GetRegistry().FindByExactPath(path) != nullptr;
				if (exists && path != editor.GetScenePath() && !context.GetBool("overwrite"))
					return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", path), "Pass \"overwrite\": true to replace it.").WithData("path", path);
			}
			if (std::optional<CommandError> saved = editor.SaveScene(path))
				return *saved;
			return Json{ { "asset", context.AssetInfo(editor.GetSceneHandle()) } };
		});

		CommandBuilder(registry, "scene.get", "Scene hierarchy")
			.Summary("Returns the entity hierarchy (or a subtree) with component names or full component values.")
			.Description("`components`: \"names\" (default), \"values\" (every field, as component.get) or \"none\". `depth` limits the levels below the roots (-1: all); deeper children are counted in `childCount`. Large scenes: lower `limit` or use entity.find.")
			.Params(Schema::Object()
					.Property("root", Schema::Ref("EntityRef").Description("Only this entity and its descendants."))
					.Property("depth", Schema::Integer().Range(-1, 64).Default(-1).Description("Levels below the roots (-1: all, up to 64; deeper children are counted in childCount)."))
					.Property("components", Schema::Enum({ "none", "names", "values" }).Default("names"))
					.Property("limit", Schema::Integer().Range(1, 100000).Default(2000).Description("Maximum entities returned.")))
			.Result(Schema::Object()
					.Required("scene", Schema::Ref("SceneInfo"))
					.Required("entities", Schema::Array(EntityNodeSchema()))
					.Required("count", Schema::Integer())
					.Required("truncated", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			TreeOptions options;
			options.MaxDepth = context.GetInteger("depth");
			options.Components = context.GetString("components");
			options.Limit = static_cast<size_t>(context.GetInteger("limit"));

			std::vector<Entity> roots;
			if (params.contains("root"))
			{
				Expected<Entity> root = context.ResolveEntity(params["root"]);
				if (!root)
					return root.GetError();
				roots.push_back(*root);
			}
			else
			{
				for (UUID id : context.GetScene().GetRootEntities())
					roots.push_back(context.GetScene().GetEntityByUUID(id));
			}

			Json entities = Json::array();
			for (const Entity& root : roots)
			{
				if (options.Count >= options.Limit)
				{
					options.Truncated = true;
					break;
				}
				entities.push_back(BuildNode(root, 0, options));
			}
			Json result = Json::object();
			result["scene"] = MakeSceneInfo(context);
			result["entities"] = std::move(entities);
			result["count"] = options.Count;
			result["truncated"] = options.Truncated;
			return result;
		});

		CommandBuilder(registry, "scene.list", "List scenes")
			.Summary("Lists the project's scene assets.")
			.Result(Schema::Object().Required("scenes", Schema::Array(Schema::Ref("AssetInfo"))).Required("open", Schema::String()).Required("start", Schema::String()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Json scenes = Json::array();
			for (AssetHandle handle : AssetManager::GetActive().GetAllAssets(AssetType::Scene))
				scenes.push_back(context.AssetInfo(handle));
			std::sort(scenes.begin(), scenes.end(), [](const Json& left, const Json& right) { return left["path"].get<std::string>() < right["path"].get<std::string>(); });
			Json result = Json::object();
			result["scenes"] = std::move(scenes);
			result["open"] = context.GetEditor().GetScenePath();
			result["start"] = AssetPath::ToGenericUTF8(context.GetEditor().GetProject()->GetSettings().StartScene);
			return result;
		});
	}

}
