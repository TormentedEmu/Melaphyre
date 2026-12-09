#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>
#include <unordered_map>

namespace Melaphyre::BuiltinCommands {

	namespace {

		// Pairs the entities of two subtrees with the same shape (a copy and its original).
		void MapSubtrees(Entity source, Entity copy, std::vector<std::pair<Entity, Entity>>& pairs)
		{
			pairs.emplace_back(source, copy);
			const std::vector<Entity> sourceChildren = source.GetChildren();
			const std::vector<Entity> copyChildren = copy.GetChildren();
			for (size_t i = 0; i < sourceChildren.size() && i < copyChildren.size(); i++)
				MapSubtrees(sourceChildren[i], copyChildren[i], pairs);
		}

		// The outermost entity of the prefab instance `entity` belongs to.
		Entity FindInstanceRoot(Entity entity)
		{
			const PrefabInstanceComponent* instance = entity.TryGetComponent<PrefabInstanceComponent>();
			if (!instance)
				return {};
			Entity root = entity;
			for (Entity parent = entity.GetParent(); parent.IsValid(); parent = parent.GetParent())
			{
				const PrefabInstanceComponent* parentInstance = parent.TryGetComponent<PrefabInstanceComponent>();
				if (!parentInstance || parentInstance->Prefab != instance->Prefab)
					break;
				root = parent;
			}
			return root;
		}

		Expected<Entity> RequireInstanceRoot(CommandContext& context, const Json& reference)
		{
			Expected<Entity> entity = context.ResolveEntity(reference);
			if (!entity)
				return entity;
			Entity root = FindInstanceRoot(*entity);
			if (!root.IsValid())
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is not part of a prefab instance", entity->GetName()), "Create one with prefab.instantiate, or make a prefab with prefab.create.").WithData("reason", "not a prefab instance");
			return root;
		}

		// Writes a prefab built from a scene subtree; returns the handle and pairs (scene entity, prefab entity).
		struct WrittenPrefab
		{
			AssetHandle Handle = 0;
			std::vector<std::pair<Entity, Entity>> Pairs;
			Ref<Scene> PrefabScene;
		};

		Expected<WrittenPrefab> WritePrefab(CommandContext& context, Entity root, const std::string& path)
		{
			WrittenPrefab written;
			written.PrefabScene = CreateRef<Scene>(AssetPath::GetStem(path));
			Entity copy = written.PrefabScene->CopyEntityFrom(*root.GetScene(), root);
			if (!copy.IsValid())
				return CommandError::Make(ErrorCode::InternalError, fmt::format("'{}' could not be copied into a prefab", root.GetName()));
			MapSubtrees(root, copy, written.Pairs);
			// A prefab does not nest other prefabs' links.
			for (const auto& [source, prefabEntity] : written.Pairs)
			{
				if (prefabEntity.HasComponent<PrefabInstanceComponent>())
					written.PrefabScene->GetRegistry().remove<PrefabInstanceComponent>(prefabEntity.GetHandle());
			}

			const std::string text = SceneSerializer::SerializePrefab(Prefab(written.PrefabScene));
			const std::filesystem::path file = AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), path);
			context.TouchNewFolders(path);
			context.TouchFile(path);
			if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
				return CommandError::Make(ErrorCode::IoError, folder.GetError());
			if (Result<void> saved = FileSystem::WriteTextAtomic(file, text); saved.IsError())
				return CommandError::Make(ErrorCode::IoError, saved.GetError()).WithData("path", path);
			EditorAssetManager* assets = context.GetEditor().GetAssetManager();
			if (!assets)
				return CommandError::Make(ErrorCode::Unsupported, "The project's assets are read-only");
			if (const AssetRecord* record = assets->GetRegistry().FindByExactPath(path))
			{
				written.Handle = record->Handle;
				if (Result<void> reimported = assets->ReimportAsset(record->Handle); reimported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, reimported.GetError());
			}
			else
			{
				Result<AssetHandle> imported = assets->ImportAsset(path);
				if (imported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, imported.GetError());
				written.Handle = *imported;
			}
			return written;
		}

		void LinkInstance(CommandContext& context, const WrittenPrefab& prefab)
		{
			for (const auto& [instance, prefabEntity] : prefab.Pairs)
			{
				Entity target = instance;
				context.Touch(target);
				PrefabInstanceComponent& link = target.AddOrReplaceComponent<PrefabInstanceComponent>();
				link.Prefab = prefab.Handle;
				link.SourceEntity = prefabEntity.GetUUID();
			}
		}

		Expected<glm::vec3> ReadVector(const Json& json, std::string_view name)
		{
			glm::vec3 vector(0.0f);
			for (int i = 0; i < 3; i++)
			{
				const double component = json[static_cast<size_t>(i)].get<double>();
				if (!std::isfinite(component))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}[{}] is not a finite number", name, i));
				vector[i] = static_cast<float>(component);
			}
			return vector;
		}

	}

	void RegisterPrefabCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "prefab.create", "Create a prefab")
			.Summary("Saves an entity and its descendants as a .prefab asset; by default the entity becomes an instance of it.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Required("path", Schema::Ref("ProjectPath").Description("e.g. \"Assets/Prefabs/Enemy.prefab\" (the extension is added when missing)."))
					.Property("replaceWithInstance", Schema::Boolean().Default(true).Description("Link the scene entities to the new prefab."))
					.Property("overwrite", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("prefab", Schema::Ref("AssetInfo")).Required("instance", Schema::Ref("EntityInfo").Nullable()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AlreadyExists, ErrorCode::PathOutsideProject, ErrorCode::PathOutsideAssets, ErrorCode::ProtectedPath, ErrorCode::IoError })
			.Example("Turn the enemy into a prefab", Json{ { "entity", "Enemy" }, { "path", "Assets/Prefabs/Enemy.prefab" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			Expected<std::string> resolved = context.ResolveProjectPath(context.GetString("path"));
			if (!resolved)
				return resolved.GetError();
			std::string path = *resolved;
			if (AssetPath::GetExtension(path) != ".prefab")
				path += ".prefab";
			if (FileSystem::Exists(AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), path)) && !context.GetBool("overwrite"))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", path), "Pass \"overwrite\": true, or apply instance changes with prefab.apply.").WithData("path", path);
			Expected<WrittenPrefab> prefab = WritePrefab(context, *entity, path);
			if (!prefab)
				return prefab.GetError();
			if (context.GetBool("replaceWithInstance"))
				LinkInstance(context, *prefab);
			return Json{ { "prefab", context.AssetInfo(prefab->Handle) }, { "instance", context.GetBool("replaceWithInstance") ? CommandContext::EntityInfo(*entity) : Json(nullptr) } };
		});

		CommandBuilder(registry, "prefab.instantiate", "Instantiate a prefab or model")
			.Summary("Creates entities from a prefab (linked instance) or a model (glTF: one entity per node with meshes and materials).")
			.Params(Schema::Object()
					.Required("prefab", Schema::Ref("AssetRef").Description("A .prefab asset or a model (.glb/.gltf)."))
					.Property("parent", Schema::Ref("EntityRef"))
					.Property("siblingIndex", Schema::Integer().Minimum(0).Description("The instance's place among its parent's children (or the roots); past the end: last. Default: last."))
					.Property("name", Schema::String().MinLength(1).MaxLength(256))
					.Property("position", Schema::Ref("Vec3"))
					.Property("rotation", Schema::Ref("Vec3").Description("Euler degrees."))
					.Property("scale", Schema::Ref("Vec3"))
					.Property("select", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("id", Schema::String()).Required("name", Schema::String()).Required("path", Schema::String()).Required("prefab", Schema::Ref("AssetInfo")).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::EntityNotFound, ErrorCode::ImportFailed })
			.Example("Spawn an enemy", Json::parse(R"({"prefab":"Assets/Prefabs/Enemy.prefab","position":[4,0,0]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<AssetHandle> handle = context.ResolveAsset(params["prefab"]);
			if (!handle)
				return handle.GetError();
			const AssetType type = AssetManager::GetActive().GetAssetType(*handle);
			if (type != AssetType::Prefab && type != AssetType::Model)
				return CommandError::Make(ErrorCode::TypeMismatch, fmt::format("'{}' is a {}, expected a Prefab or a Model", context.GetString("prefab"), AssetTypeToString(type)))
					.WithData("expected", "Prefab")
					.WithData("actual", std::string(AssetTypeToString(type)));
			Entity parent;
			if (params.contains("parent"))
			{
				Expected<Entity> resolved = context.ResolveEntity(params["parent"]);
				if (!resolved)
					return resolved.GetError();
				parent = *resolved;
			}
			Scene& scene = context.GetScene();
			Entity root;
			if (type == AssetType::Prefab)
			{
				Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(*handle);
				if (!prefab)
					return CommandError::Make(ErrorCode::ImportFailed, fmt::format("The prefab '{}' could not be loaded (see the log)", context.GetString("prefab")));
				root = scene.Instantiate(*prefab, std::nullopt, std::nullopt, parent);
			}
			else
			{
				Ref<Model> model = AssetManager::GetAsset<Model>(*handle);
				if (!model)
					return CommandError::Make(ErrorCode::ImportFailed, fmt::format("The model '{}' could not be loaded (see the log)", context.GetString("prefab")));
				root = ModelInstantiator::Instantiate(scene, *model, parent);
			}
			if (!root.IsValid())
				return CommandError::Make(ErrorCode::InternalError, "The scene rejected the new entities");
			context.MarkCreatedSubtree(root);
			if (context.Has("siblingIndex"))
				static_cast<void>(scene.SetSiblingIndex(root, static_cast<size_t>(context.GetInteger("siblingIndex"))));
			if (context.Has("name"))
				root.SetName(context.GetString("name"));
			TransformComponent& transform = root.GetTransform();
			for (const char* key : { "position", "rotation", "scale" })
			{
				if (!params.contains(key))
					continue;
				Expected<glm::vec3> value = ReadVector(params[key], key);
				if (!value)
					return value.GetError();
				if (std::string_view(key) == "position")
					transform.Translation = *value;
				else if (std::string_view(key) == "rotation")
					transform.SetRotationEuler(*value);
				else
					transform.Scale = *value;
			}
			if (context.GetBool("select"))
				context.GetEditor().GetSelection().Set({ SelectionKind::Entities, { root.GetUUID() }, {}, root.GetUUID() });
			Json result = CommandContext::EntityInfo(root);
			result["prefab"] = context.AssetInfo(*handle);
			return context.Finish(std::move(result));
		});

		CommandBuilder(registry, "prefab.apply", "Apply instance to prefab")
			.Summary("Writes a prefab instance (the whole subtree) back to its .prefab file.")
			.Description("Whole-instance apply: the prefab becomes a copy of the instance. Other instances in the open scene are not updated (instantiate them again, or prefab.revert them).")
			.Params(Schema::Object().Required("instance", Schema::Ref("EntityRef").Description("Any entity of the instance.")))
			.Result(Schema::Object().Required("prefab", Schema::Ref("AssetInfo")))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::NotAllowed, ErrorCode::IoError })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> root = RequireInstanceRoot(context, params["instance"]);
			if (!root)
				return root.GetError();
			const AssetHandle handle = root->GetComponent<PrefabInstanceComponent>().Prefab;
			const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindRecord(handle);
			if (!record)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("The prefab {} of '{}' no longer exists", handle, root->GetName()));
			// A copy: the record may change while the prefab is re-imported.
			const std::string prefabPath = record->Path;
			Expected<WrittenPrefab> prefab = WritePrefab(context, *root, prefabPath);
			if (!prefab)
				return prefab.GetError();
			LinkInstance(context, *prefab);
			return Json{ { "prefab", context.AssetInfo(prefab->Handle) } };
		});

		CommandBuilder(registry, "prefab.revert", "Revert instance")
			.Summary("Replaces a prefab instance with a fresh copy of its prefab, keeping its parent, place, name and root transform.")
			.Description("The instance's entities are recreated: their ids change (the result has the new root id).")
			.Params(Schema::Object().Required("instance", Schema::Ref("EntityRef")))
			.Result(Schema::Object().Required("id", Schema::String()).Required("name", Schema::String()).Required("path", Schema::String()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::NotAllowed, ErrorCode::AssetNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> root = RequireInstanceRoot(context, params["instance"]);
			if (!root)
				return root.GetError();
			Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(root->GetComponent<PrefabInstanceComponent>().Prefab);
			if (!prefab)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("The prefab of '{}' could not be loaded", root->GetName()));
			Scene& scene = context.GetScene();
			const Entity parent = root->GetParent();
			const size_t index = scene.GetSiblingIndex(*root);
			const TransformComponent transform = root->GetTransform();
			const std::string name = root->GetName();
			context.TouchSubtree(*root);
			scene.DestroyEntity(*root);
			Entity copy = scene.Instantiate(*prefab, std::nullopt, std::nullopt, parent);
			if (!copy.IsValid())
				return CommandError::Make(ErrorCode::InternalError, "The prefab could not be instantiated");
			context.MarkCreatedSubtree(copy);
			copy.GetTransform() = transform;
			copy.SetName(name);
			static_cast<void>(scene.SetSiblingIndex(copy, index));
			return context.Finish(CommandContext::EntityInfo(copy));
		});

		CommandBuilder(registry, "prefab.unpack", "Unpack instance")
			.Summary("Turns a prefab instance into plain entities (removes the prefab link).")
			.Params(Schema::Object().Required("instance", Schema::Ref("EntityRef")))
			.Result(Schema::Object().Required("id", Schema::String()).Required("name", Schema::String()).Required("path", Schema::String()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::NotAllowed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> root = RequireInstanceRoot(context, params["instance"]);
			if (!root)
				return root.GetError();
			const AssetHandle prefab = root->GetComponent<PrefabInstanceComponent>().Prefab;
			std::vector<Entity> stack = { *root };
			while (!stack.empty())
			{
				Entity entity = stack.back();
				stack.pop_back();
				if (const PrefabInstanceComponent* link = entity.TryGetComponent<PrefabInstanceComponent>(); link && link->Prefab == prefab)
				{
					context.Touch(entity);
					entity.RemoveComponent<PrefabInstanceComponent>();
				}
				for (const Entity& child : entity.GetChildren())
					stack.push_back(child);
			}
			return context.Finish(CommandContext::EntityInfo(*root));
		});

		CommandBuilder(registry, "prefab.info", "Prefab instance information")
			.Summary("Returns the prefab an entity belongs to, the instance root and whether the instance differs from the prefab.")
			.Params(Schema::Object().Required("entity", Schema::Ref("EntityRef")))
			.Result(Schema::Object()
					.Required("prefab", Schema::Ref("AssetInfo").Nullable())
					.Required("root", Schema::Ref("EntityInfo"))
					.Required("sourceEntity", Schema::String())
					.Required("modified", Schema::Boolean().Description("The instance (except its root's transform and name) differs from the prefab.")))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::NotAllowed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			Entity root = FindInstanceRoot(*entity);
			if (!root.IsValid())
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is not part of a prefab instance", entity->GetName())).WithData("reason", "not a prefab instance");
			const PrefabInstanceComponent& link = entity->GetComponent<PrefabInstanceComponent>();
			bool modified = true;
			if (Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(link.Prefab))
			{
				std::vector<std::pair<Entity, Entity>> pairs;
				MapSubtrees(root, prefab->GetRootEntity(), pairs);
				size_t instanceCount = 0;
				for (std::vector<Entity> stack = { root }; !stack.empty();)
				{
					Entity current = stack.back();
					stack.pop_back();
					instanceCount++;
					for (const Entity& child : current.GetChildren())
						stack.push_back(child);
				}
				modified = instanceCount != prefab->GetScene()->GetEntityCount();
				for (size_t i = 0; i < pairs.size() && !modified; i++)
				{
					Json instance = ValueJson::EntityComponentsToWire(pairs[i].first);
					Json source = ValueJson::EntityComponentsToWire(pairs[i].second);
					instance.erase("PrefabInstance");
					source.erase("PrefabInstance");
					if (i == 0)
					{
							// The root's place and name are the instance's own.
						instance.erase("Transform");
						source.erase("Transform");
						instance["EntityInfo"].erase("Name");
						source["EntityInfo"].erase("Name");
					}
					modified = instance != source;
				}
			}
			return Json{ { "prefab", context.AssetInfo(link.Prefab) }, { "root", CommandContext::EntityInfo(root) }, { "sourceEntity", std::to_string(static_cast<uint64_t>(link.SourceEntity)) }, { "modified", modified } };
		});
	}

}
