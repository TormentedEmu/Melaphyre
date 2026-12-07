#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Navigation/NavMeshBuilder.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Physics/PhysicsAssets.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

// navigation.*: baking NavMeshSurfaces and inspecting navmeshes and agents for AI agents
// (Docs/Design/Navigation.md §6). The Inspector's Bake button runs navigation.bake.

namespace Melaphyre::BuiltinCommands {

	namespace {

		Json VectorJson(const glm::vec3& value)
		{
			return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) });
		}

		std::optional<glm::vec3> ReadVector(const Json& params, std::string_view key)
		{
			const Json* value = JsonUtils::Find(params, key);
			if (!value || !value->is_array() || value->size() != 3)
				return std::nullopt;
			glm::vec3 result(0.0f);
			for (size_t i = 0; i < 3; i++)
			{
				if (!(*value)[i].is_number() || !Math::IsFiniteFloat((*value)[i].get<double>()))
					return std::nullopt;
				result[static_cast<glm::length_t>(i)] = static_cast<float>((*value)[i].get<double>());
			}
			return result;
		}

		// The surface to bake: the given entity, or the scene's first NavMeshSurface.
		Expected<Entity> ResolveSurface(CommandContext& context, const Json& params)
		{
			if (params.contains("entity"))
			{
				Expected<Entity> entity = context.ResolveEntity(params["entity"]);
				if (!entity)
					return entity.GetError();
				if (!entity->HasComponent<NavMeshSurfaceComponent>())
					return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("'{}' has no NavMeshSurface", entity->GetName()), "Add one with component.add {\"component\": \"NavMeshSurface\"}.")
						.WithData("entity", CommandContext::EntityInfo(*entity));
				return *entity;
			}
			for (const Entity& entity : context.GetScene().GetEntitiesInHierarchyOrder())
			{
				if (entity.HasComponent<NavMeshSurfaceComponent>())
					return entity;
			}
			return CommandError::Make(ErrorCode::ComponentMissing, "The scene has no NavMeshSurface", "Add one to an entity (component.add {\"component\": \"NavMeshSurface\"}), usually the level's root.");
		}

		std::string NormalizedOr(std::string path)
		{
			Result<std::string> normal = AssetPath::Normalize(path);
			return normal.IsOk() ? *normal : path;
		}

		// Where a surface's navmesh is written: "<scene folder>/<scene>.navmesh" ("<scene>-<entity id>" when
		// the scene has several surfaces). The surface's current file is kept when it is one of this scene's
		// names (one surface then several, or the other way); a file of another scene (the surface came with
		// a copied scene or prefab) is never overwritten.
		std::string NavMeshPathFor(CommandContext& context, Entity surface)
		{
			const std::string& scenePath = context.GetEditor().GetScenePath();
			const std::string stem = scenePath.empty() ? std::string("Scene") : AssetPath::GetStem(scenePath);
			const std::string folder = scenePath.empty() ? std::string("Assets") : AssetPath::GetDirectory(scenePath);
			const std::string single = NormalizedOr(fmt::format("{}/{}.navmesh", folder, stem));
			const std::string several = NormalizedOr(fmt::format("{}/{}-{}.navmesh", folder, stem, static_cast<uint64_t>(surface.GetUUID())));
			const NavMeshSurfaceComponent& component = surface.GetComponent<NavMeshSurfaceComponent>();
			if (static_cast<uint64_t>(component.NavMeshData) != 0)
			{
				if (const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(component.NavMeshData); metadata && (metadata->Path == single || metadata->Path == several))
					return metadata->Path;
			}
			size_t surfaces = 0;
			for (const Entity& entity : context.GetScene().GetEntitiesInHierarchyOrder())
				surfaces += entity.HasComponent<NavMeshSurfaceComponent>() ? 1 : 0;
			return surfaces > 1 ? several : single;
		}

		Json DataJson(const NavMeshData& data)
		{
			return Json{ { "polygons", data.GetPolygonCount() }, { "vertices", data.GetVertexCount() }, { "boundsMin", VectorJson(data.GetBoundsMin()) }, { "boundsMax", VectorJson(data.GetBoundsMax()) },
				{ "bytes", data.GetTileData().size() } };
		}

	}

	void RegisterNavigationCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "navigation.bake", "Bake a navmesh")
			.Summary("Bakes a NavMeshSurface (default: the scene's first) from the scene's static geometry, writes it as a .navmesh asset next to the scene and assigns it to the surface.")
			.Description("The surface's fields choose the geometry (UseGeometry: static colliders or static MeshRenderers; CollectChildrenOnly; IncludeLayers) and the agent (AgentRadius, AgentHeight, MaxSlope, StepHeight, VoxelSize). "
						 "Entities with a Rigidbody, CharacterController or NavMeshAgent (or under one) never bake. The file is <scene folder>/<scene>.navmesh (<scene>-<entity id>.navmesh with several surfaces); re-baking overwrites it, "
						 "never another scene's file (a scene saved under a new name gets its own). Save the scene afterwards (scene.save).")
			.Params(Schema::Object().Property("entity", Schema::Ref("EntityRef").Description("The entity with the NavMeshSurface.")))
			.Result(Schema::Object()
					.Required("entity", Schema::Ref("EntityInfo"))
					.Required("path", Schema::String())
					.Required("handle", Schema::String())
					.Required("polygons", Schema::Integer())
					.Required("vertices", Schema::Integer())
					.Required("sources", Schema::Integer().Description("Colliders or meshes baked."))
					.Required("warnings", Schema::Array(Schema::String()))
					.Property("boundsMin", Schema::Array(Schema::Number()))
					.Property("boundsMax", Schema::Array(Schema::Number()))
					.Property("bytes", Schema::Integer()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Example("Bake the scene's surface", Json::object())
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> surface = ResolveSurface(context, params);
			if (!surface)
				return surface.GetError();
			const NavMeshInputGeometry geometry = CollectNavMeshGeometry(*surface, LoadMeshColliderFromAssets);
			const NavMeshBakeSettings settings = MakeNavMeshBakeSettings(surface->GetComponent<NavMeshSurfaceComponent>());
			Result<Ref<NavMeshData>> baked = BakeNavMesh(geometry, settings);
			if (baked.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' could not be baked: {}", surface->GetName(), baked.GetError())).WithData("entity", CommandContext::EntityInfo(*surface)).WithData("warnings", geometry.Warnings);

			EditorAssetManager* assets = context.GetEditor().GetAssetManager();
			const std::string path = NavMeshPathFor(context, *surface);
			if (!assets || !path.starts_with(assets->GetAssetPathPrefix()))
				return CommandError::Make(ErrorCode::IoError, fmt::format("'{}' is outside the asset folder", path)).WithData("path", path);
			context.TouchNewFolders(path);
			context.TouchFile(path);
			const std::filesystem::path file = AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), path);
			if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
				return CommandError::Make(ErrorCode::IoError, folder.GetError()).WithData("path", path);
			const std::vector<uint8_t> bytes = (*baked)->Serialize();
			if (Result<void> written = FileSystem::WriteBinaryAtomic(file, bytes); written.IsError())
				return CommandError::Make(ErrorCode::IoError, written.GetError()).WithData("path", path);
			// The new navmesh is loaded before the command returns, also with import workers (a re-import
			// would otherwise keep the old one until a later frame).
			AssetManagerBase::ScopedSynchronousImports synchronous(*assets);
			AssetHandle handle = 0;
			if (const AssetRecord* record = assets->GetRegistry().FindByExactPath(path))
			{
				handle = record->Handle;
				if (Result<void> reimported = assets->ReimportAsset(handle); reimported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, reimported.GetError()).WithData("path", path);
			}
			else
			{
				Result<AssetHandle> imported = assets->ImportAsset(path);
				if (imported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, imported.GetError()).WithData("path", path);
				handle = *imported;
			}
			context.Touch(*surface);
			surface->GetComponent<NavMeshSurfaceComponent>().NavMeshData = handle;
			if (const ComponentInfo* info = ComponentRegistry::Find("NavMeshSurface"))
				context.GetScene().NotifyComponentChanged(*surface, *info);

			Json result = DataJson(**baked);
			result["entity"] = CommandContext::EntityInfo(*surface);
			result["path"] = path;
			result["handle"] = std::to_string(static_cast<uint64_t>(handle));
			result["sources"] = geometry.SourceCount;
			result["warnings"] = geometry.Warnings;
			return result;
		});

		CommandBuilder(registry, "navigation.info", "Navigation state")
			.Summary("Returns the scene's NavMeshSurfaces with their baked navmeshes (polygons, bounds) and, in play mode, every NavMeshAgent's position, destination, path state and velocity.")
			.Result(Schema::Object().Required("surfaces", Schema::Array(Schema::Object().AnyProperties())).Required("agents", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Scene& scene = context.GetScene();
			Json surfaces = Json::array();
			Json agents = Json::array();
			for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
			{
				if (const NavMeshSurfaceComponent* surface = entity.TryGetComponent<NavMeshSurfaceComponent>())
				{
					Json item = Json{ { "entity", CommandContext::EntityInfo(entity) }, { "baked", static_cast<uint64_t>(surface->NavMeshData) != 0 } };
					if (Ref<NavMeshData> data = static_cast<uint64_t>(surface->NavMeshData) != 0 ? AssetManager::GetAsset<NavMeshData>(surface->NavMeshData) : nullptr)
						item.update(DataJson(*data));
					surfaces.push_back(std::move(item));
				}
				if (const NavMeshAgentComponent* agent = entity.TryGetComponent<NavMeshAgentComponent>(); agent && context.GetEditor().IsPlaying())
				{
					agents.push_back(Json{ { "entity", CommandContext::EntityInfo(entity) },
						{ "position", VectorJson(glm::vec3(scene.GetWorldTransform(entity)[3])) },
						{ "hasPath", agent->HasPath },
						{ "isStopped", agent->IsStopped },
						{ "destination", VectorJson(agent->Destination) },
						{ "remainingDistance", JsonUtils::Number(agent->RemainingDistance) },
						{ "velocity", VectorJson(agent->Velocity) } });
				}
			}
			return Json{ { "surfaces", std::move(surfaces) }, { "agents", std::move(agents) } };
		});

		CommandBuilder(registry, "navigation.findPath", "Find a navmesh path")
			.Summary("Play mode: the path an agent would walk between two world points on the scene's navmesh (corners), and whether it reaches the end.")
			.Params(Schema::Object().Required("from", Schema::Array(Schema::Number()).MinItems(3).MaxItems(3)).Required("to", Schema::Array(Schema::Number()).MinItems(3).MaxItems(3)))
			.Result(Schema::Object().Required("found", Schema::Boolean()).Required("points", Schema::Array(Schema::Array(Schema::Number()))).Required("complete", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::InvalidValue, ErrorCode::NotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const std::optional<glm::vec3> from = ReadVector(params, "from");
			const std::optional<glm::vec3> to = ReadVector(params, "to");
			if (!from || !to)
				return CommandError::Make(ErrorCode::InvalidValue, "from and to are [x, y, z] of finite numbers");
			NavigationSystem* navigation = NavigationSystem::Get(context.GetScene());
			const NavMeshQuery* query = navigation ? navigation->GetQuery() : nullptr;
			if (!query)
				return CommandError::Make(ErrorCode::NotFound, "The play scene has no baked navmesh", "Bake one with navigation.bake in edit mode.");
			const std::optional<NavMeshPath> path = query->FindPath(*from, *to);
			Json points = Json::array();
			if (path)
			{
				for (const glm::vec3& point : path->Points)
					points.push_back(VectorJson(point));
			}
			return Json{ { "found", path.has_value() }, { "points", std::move(points) }, { "complete", path && path->Complete } };
		});
	}

}
