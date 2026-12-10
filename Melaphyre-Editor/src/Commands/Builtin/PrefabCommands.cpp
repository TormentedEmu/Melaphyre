#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/PrefabInstance.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"
#include "Melaphyre/UI/UIComponents.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace Melaphyre::BuiltinCommands {

	namespace {

		// The entity, then everything below it, parents first; nothing below an entity `stop` is true for.
		template<typename Stop>
		std::vector<Entity> CollectSubtree(Entity root, Stop&& stop)
		{
			std::vector<Entity> entities;
			std::vector<Entity> stack = { root };
			while (!stack.empty())
			{
				Entity entity = stack.back();
				stack.pop_back();
				if (entity != root && stop(entity))
					continue;
				entities.push_back(entity);
				const std::vector<Entity> children = entity.GetChildren();
				stack.insert(stack.end(), children.rbegin(), children.rend());
			}
			return entities;
		}

		Expected<Entity> RequireInstanceRoot(CommandContext& context, const Json& reference)
		{
			Expected<Entity> entity = context.ResolveEntity(reference);
			if (!entity)
				return entity;
			Entity root = PrefabInstance::FindRoot(*entity);
			if (!root.IsValid())
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is not part of a prefab instance", entity->GetName()), "Create one with prefab.instantiate, or make a prefab with prefab.create.").WithData("reason", "not a prefab instance");
			return root;
		}

		// The prefab of an instance, loaded; null when it is gone or broken.
		Ref<Prefab> LoadInstancePrefab(Entity root)
		{
			Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(root.GetComponent<PrefabInstanceComponent>().Prefab);
			if (!prefab || !prefab->GetRootEntity())
				return nullptr;
			prefab->UpdateNestedInstances();
			return prefab;
		}

		// Writes a prefab built from a scene subtree; returns the handle and pairs (scene entity, prefab entity).
		struct WrittenPrefab
		{
			AssetHandle Handle = 0;
			std::vector<std::pair<Entity, UUID>> Pairs;
		};

		// `applied`: the instance of the prefab at `path` that is written back to it. The prefab's entities
		// then keep their IDs, which its instances in every scene name, and its root keeps its name and place:
		// those an instance has are its own.
		Expected<WrittenPrefab> WritePrefab(CommandContext& context, Entity root, const std::string& path, const PrefabInstance* applied)
		{
			std::unordered_map<UUID, UUID> ids;
			if (applied)
			{
				for (const auto& [entity, source] : applied->GetPairs())
					ids.emplace(entity.GetUUID(), source.GetUUID());
			}
			const Ref<Scene> prefabScene = CreateRef<Scene>(AssetPath::GetStem(path));
			Entity copy = prefabScene->CopyEntityFrom(*root.GetScene(), root, Entity(), ids);
			if (!copy.IsValid())
				return CommandError::Make(ErrorCode::InternalError, fmt::format("'{}' could not be copied into a prefab", root.GetName()));

			// The prefab's own entities carry no link; instances of other prefabs inside it keep theirs.
			const PrefabInstanceComponent* link = root.TryGetComponent<PrefabInstanceComponent>();
			const AssetHandle own = link ? link->Prefab : AssetHandle(0);
			const auto isOtherInstance = [own](Entity entity) {
				const PrefabInstanceComponent* instance = entity.TryGetComponent<PrefabInstanceComponent>();
				return instance && instance->Prefab != own;
			};
			WrittenPrefab written;
			for (Entity entity : CollectSubtree(root, isOtherInstance))
			{
				const UUID id = ids.at(entity.GetUUID());
				written.Pairs.emplace_back(entity, id);
				Entity prefabEntity = prefabScene->GetEntityByUUID(id);
				if (prefabEntity.HasComponent<PrefabInstanceComponent>())
					prefabEntity.RemoveComponent<PrefabInstanceComponent>();
			}
			PrefabInstance::RecordAll(*prefabScene);

			if (applied)
			{
				const Entity before = applied->GetPairs().front().second;
				copy.SetName(before.GetName());
				const glm::vec3 scale = copy.GetTransform().Scale;
				copy.GetTransform() = before.GetTransform();
				copy.GetTransform().Scale = scale;
				if (copy.HasComponent<RectTransformComponent>() && before.HasComponent<RectTransformComponent>())
					copy.GetComponent<RectTransformComponent>() = before.GetComponent<RectTransformComponent>();
			}

			const std::string text = SceneSerializer::SerializePrefab(Prefab(prefabScene));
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
			for (const auto& [instance, source] : prefab.Pairs)
			{
				Entity target = instance;
				context.Touch(target);
				PrefabInstanceComponent& link = target.AddOrReplaceComponent<PrefabInstanceComponent>();
				link.Prefab = prefab.Handle;
				link.SourceEntity = source;
				link.Overrides.clear();
			}
		}

		void MarkCreated(CommandContext& context, const PrefabUpdate& update)
		{
			for (Entity created : update.Created)
				context.MarkCreatedSubtree(created);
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
			.Description("Instances of other prefabs among the descendants stay instances of those prefabs, inside the new one.")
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
			Expected<WrittenPrefab> prefab = WritePrefab(context, *entity, path, nullptr);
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
			.Summary("Writes a prefab instance (the whole subtree) back to its .prefab file and updates the prefab's other instances.")
			.Description("The prefab becomes a copy of the instance, except for the instance's own name, position and rotation. The other instances in the open scene follow at once, "
						 "those in other scenes when they are opened or loaded; each keeps the values it has of its own (prefab.info lists them).")
			.Params(Schema::Object().Required("instance", Schema::Ref("EntityRef").Description("Any entity of the instance.")))
			.Result(Schema::Object().Required("prefab", Schema::Ref("AssetInfo")).Required("updatedInstances", Schema::Integer().Description("Other instances in the open scene that changed.")))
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

			// What each other instance has of its own, against the prefab as it was.
			const Ref<Prefab> before = LoadInstancePrefab(*root);
			std::optional<PrefabInstance> applied;
			std::vector<std::pair<UUID, PrefabOverrides>> others;
			if (before)
			{
				applied.emplace(*root, before);
				for (Entity other : PrefabInstance::FindRoots(context.GetScene(), handle))
				{
					const PrefabInstance instance(other, before);
					if (other != *root && instance.IsLinked())
						others.emplace_back(other.GetUUID(), instance.CollectOverrides());
				}
			}

			Expected<WrittenPrefab> written = WritePrefab(context, *root, prefabPath, applied ? &*applied : nullptr);
			if (!written)
				return written.GetError();
			LinkInstance(context, *written);

			int64_t updated = 0;
			if (const Ref<Prefab> prefab = LoadInstancePrefab(*root))
			{
				for (const auto& [id, overrides] : others)
				{
					const Entity other = context.GetScene().GetEntityByUUID(id);
					if (!other || PrefabInstance::FindRoot(other) != other)
						continue;
					context.TouchSubtree(other);
					const PrefabUpdate update = PrefabInstance(other, prefab).Update(overrides);
					MarkCreated(context, update);
					updated += update.Changed ? 1 : 0;
				}
			}
			context.GetEditor().ForgetChangedPrefabs(handle);
			return Json{ { "prefab", context.AssetInfo(written->Handle) }, { "updatedInstances", updated } };
		});

		CommandBuilder(registry, "prefab.revert", "Revert instance")
			.Summary("Makes a prefab instance equal to its prefab again, keeping its parent, place, name, position and rotation.")
			.Description("The instance's entities keep their ids. Entities added to it are deleted; instances of other prefabs inside it are made again.")
			.Params(Schema::Object().Required("instance", Schema::Ref("EntityRef")))
			.Result(Schema::Object().Required("id", Schema::String()).Required("name", Schema::String()).Required("path", Schema::String()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::NotAllowed, ErrorCode::AssetNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> root = RequireInstanceRoot(context, params["instance"]);
			if (!root)
				return root.GetError();
			const Ref<Prefab> prefab = LoadInstancePrefab(*root);
			if (!prefab)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("The prefab of '{}' could not be loaded", root->GetName()));
			context.TouchSubtree(*root);
			MarkCreated(context, PrefabInstance(*root, prefab).Revert());
			return context.Finish(CommandContext::EntityInfo(*root));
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
			// Instances inside this one, of other prefabs or the same, stay linked.
			const auto isOtherInstance = [](Entity entity) { return entity.HasComponent<PrefabInstanceComponent>() && PrefabInstance::FindRoot(entity) == entity; };
			for (Entity entity : CollectSubtree(*root, isOtherInstance))
			{
				const PrefabInstanceComponent* link = entity.TryGetComponent<PrefabInstanceComponent>();
				if (!link || link->Prefab != prefab)
					continue;
				context.Touch(entity);
				entity.RemoveComponent<PrefabInstanceComponent>();
			}
			return context.Finish(CommandContext::EntityInfo(*root));
		});

		CommandBuilder(registry, "prefab.info", "Prefab instance information")
			.Summary("Returns the prefab an entity belongs to, the instance root and what the instance has of its own.")
			.Params(Schema::Object().Required("entity", Schema::Ref("EntityRef")))
			.Result(Schema::Object()
					.Required("prefab", Schema::Ref("AssetInfo").Nullable())
					.Required("root", Schema::Ref("EntityInfo"))
					.Required("sourceEntity", Schema::String())
					.Required("modified", Schema::Boolean().Description("The instance (except its root's name, position and rotation) differs from the prefab."))
					.Required("overrides", Schema::Array(Schema::Object().Required("entity", Schema::Ref("EntityInfo")).Required("path", Schema::String())).Description("Values that stay when the prefab changes: \"SphereCollider/Radius\", \"Script/Scripts/0/Properties/speed\"; \"+Light\" is a component the instance added, \"-Light\" one it removed, \"Relationship/Parent\" another parent."))
					.Required("added", Schema::Array(Schema::Ref("EntityInfo")).Description("Entities in the instance that are not the prefab's (of other prefabs' instances, the roots)."))
					.Required("removed", Schema::Array(Schema::String()).Description("Names of the prefab's entities the instance deleted.")))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::NotAllowed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			Entity root = PrefabInstance::FindRoot(*entity);
			if (!root.IsValid())
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is not part of a prefab instance", entity->GetName())).WithData("reason", "not a prefab instance");
			const PrefabInstanceComponent& link = entity->GetComponent<PrefabInstanceComponent>();
			Json overridesJson = Json::array();
			Json added = Json::array();
			std::vector<std::string> removed;
			bool modified = true;
			if (const Ref<Prefab> prefab = LoadInstancePrefab(root))
			{
				const PrefabInstance instance(root, prefab);
				const PrefabOverrides overrides = instance.CollectOverrides();
				for (const auto& [pairEntity, source] : instance.GetPairs())
				{
					const auto paths = overrides.Paths.find(source.GetUUID());
					if (paths == overrides.Paths.end())
						continue;
					for (const std::string& path : paths->second)
						overridesJson.push_back(Json{ { "entity", CommandContext::EntityInfo(pairEntity) }, { "path", path } });
				}
				const std::vector<Entity> sources = prefab->GetScene()->GetEntitiesInHierarchyOrder();
				for (Entity other : instance.GetOthers())
				{
					// The instances the prefab itself contains are not the instance's doing.
					const PrefabInstanceComponent* otherLink = other.TryGetComponent<PrefabInstanceComponent>();
					const auto isSame = [&](Entity source) {
						const PrefabInstanceComponent* sourceLink = source.TryGetComponent<PrefabInstanceComponent>();
						return sourceLink && sourceLink->Prefab == otherLink->Prefab && sourceLink->SourceEntity == otherLink->SourceEntity && source.GetName() == other.GetName();
					};
					if (!otherLink || std::ranges::none_of(sources, isSame))
						added.push_back(CommandContext::EntityInfo(other));
				}
				for (UUID id : overrides.Removed)
					removed.push_back(prefab->GetScene()->GetEntityByUUID(id).GetName());
				std::sort(removed.begin(), removed.end());
				modified = !overrides.IsEmpty() || !overrides.Own.empty() || !added.empty();
			}
			// Null for a prefab that was deleted.
			const Json prefabInfo = AssetManager::GetActive().GetMetadata(link.Prefab) ? context.AssetInfo(link.Prefab) : Json(nullptr);
			return Json{ { "prefab", prefabInfo }, { "root", CommandContext::EntityInfo(root) }, { "sourceEntity", std::to_string(static_cast<uint64_t>(link.SourceEntity)) }, { "modified", modified },
				{ "overrides", std::move(overridesJson) }, { "added", std::move(added) }, { "removed", std::move(removed) } };
		});
	}

}
