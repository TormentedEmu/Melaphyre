#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Asset/LODGroupSetup.h"
#include "Melaphyre/Renderer/LODSelection.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>
#include <vector>

// LOD groups through the command layer (Docs/Design/Instancing.md §5.5): set a group up from children named
// "<name>_LOD<n>" or from explicit levels, recalculate its bounds, and read the level the main camera shows.
// The fields themselves (thresholds, ForceLOD) are component.set/setField; setup and bounds are undoable.

namespace Melaphyre::BuiltinCommands {

	namespace {

		Json VectorJson(const glm::vec3& value)
		{
			return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) });
		}

		Json GroupJson(CommandContext& context, Entity entity)
		{
			const LODGroupComponent& group = entity.GetComponent<LODGroupComponent>();
			Json levels = Json::array();
			for (const LODLevel& level : group.Levels)
			{
				Json renderers = Json::array();
				for (UUID id : level.Renderers)
				{
					if (const Entity renderer = context.GetScene().GetEntityByUUID(id))
						renderers.push_back(CommandContext::EntityInfo(renderer));
				}
				levels.push_back(Json{ { "screenRelativeHeight", JsonUtils::Number(level.ScreenRelativeHeight) }, { "renderers", std::move(renderers) } });
			}
			return Json{ { "entity", CommandContext::EntityInfo(entity) },
				{ "levels", std::move(levels) },
				{ "size", JsonUtils::Number(group.Size) },
				{ "localReferencePoint", VectorJson(group.LocalReferencePoint) },
				{ "forceLOD", group.ForceLOD } };
		}

		Schema GroupSchema()
		{
			return Schema::Object()
				.Required("entity", Schema::Ref("EntityInfo"))
				.Required("levels", Schema::Array(Schema::Object().Required("screenRelativeHeight", Schema::Number()).Required("renderers", Schema::Array(Schema::Ref("EntityInfo")))))
				.Required("size", Schema::Number())
				.Required("localReferencePoint", Schema::Ref("Vec3"))
				.Required("forceLOD", Schema::Integer());
		}

		Expected<std::vector<Entity>> ResolveGroups(CommandContext& context, const Json& entities)
		{
			Expected<std::vector<Entity>> resolved = context.ResolveEntities(entities);
			if (!resolved)
				return resolved.GetError();
			for (const Entity& entity : *resolved)
			{
				if (!entity.HasComponent<LODGroupComponent>())
				{
					return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("Entity '{}' has no LODGroup", entity.GetName()), "Set one up with lod.setup.")
						.WithData("entity", CommandContext::EntityInfo(entity))
						.WithData("component", "LODGroup");
				}
			}
			return resolved;
		}

	}

	void RegisterLODCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "lod.setup", "Set up a LOD group")
			.Summary("Gives an entity a LODGroup: from its children named <name>_LOD<n> (Unity's convention), or from explicit levels of renderer entities; then recalculates its bounds.")
			.Description("Without `levels`, two or more children named `<name>_LOD0`, `_LOD1`, ... become the levels (each shows the renderers in its subtree; a descendant that is a LOD group, or has `_LOD<n>` children itself, is listed as a nested group instead of its subtree) with default screen-relative heights (0.5, 0.25, ... halving; the last 0.01). With `levels`, each entry lists its renderers (or nested LOD groups, culled while the level is hidden) and optionally its height (the same defaults otherwise). An existing LODGroup is replaced. Thresholds and ForceLOD change with component.setField.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Property("levels", Schema::Array(Schema::Object().Required("renderers", Schema::Array(Schema::Ref("EntityRef")).MaxItems(10000)).Property("screenRelativeHeight", Schema::Number().Range(0.0, 1.0))).MinItems(1).MaxItems(LODGroupComponent::MaxLevels)))
			.Result(GroupSchema())
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::InvalidValue })
			.Example("From children Tree_LOD0, Tree_LOD1, Tree_LOD2", Json{ { "entity", "Tree" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			LODGroupComponent group;
			if (params.contains("levels"))
			{
				const Json& levels = params["levels"];
				for (size_t index = 0; index < levels.size(); index++)
				{
					LODLevel& level = group.Levels.emplace_back();
					Expected<std::vector<Entity>> renderers = context.ResolveEntities(levels[index]["renderers"]);
					if (!renderers)
						return renderers.GetError();
					for (const Entity& renderer : *renderers)
					{
						if (!renderer.HasComponent<MeshRendererComponent>() && !renderer.HasComponent<SkinnedMeshRendererComponent>() && !renderer.HasComponent<LODGroupComponent>())
							return CommandError::Make(ErrorCode::InvalidValue, fmt::format("levels[{}]: '{}' has no MeshRenderer, SkinnedMeshRenderer or LODGroup", index, renderer.GetName())).WithData("entity", CommandContext::EntityInfo(renderer));
						if (renderer == *entity)
							return CommandError::Make(ErrorCode::InvalidValue, fmt::format("levels[{}]: a LOD group cannot list itself", index)).WithData("entity", CommandContext::EntityInfo(renderer));
						level.Renderers.push_back(renderer.GetUUID());
					}
					const uint32_t count = static_cast<uint32_t>(levels.size());
					level.ScreenRelativeHeight = levels[index].contains("screenRelativeHeight") ? static_cast<float>(levels[index]["screenRelativeHeight"].get<double>()) : LODGroupSetup::DefaultScreenRelativeHeight(static_cast<uint32_t>(index), count);
				}
			}
			else
			{
				std::optional<LODGroupComponent> named = LODGroupSetup::BuildFromChildNames(*entity);
				if (!named)
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Entity '{}' has fewer than two children named <name>_LOD<n> with different n", entity->GetName()), "Name its children Tree_LOD0, Tree_LOD1, ..., or pass levels.");
				group = std::move(*named);
			}
			context.Touch(*entity);
			entity->AddOrReplaceComponent<LODGroupComponent>(std::move(group));
			LODGroupSetup::RecalculateBounds(context.GetScene(), *entity);
			return context.Finish(GroupJson(context, *entity));
		});

		CommandBuilder(registry, "lod.recalculateBounds", "Recalculate LOD group bounds")
			.Summary("Sets the Size and LocalReferencePoint of LOD groups from the bounds of every level's meshes.")
			.Params(Schema::Object().Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000)))
			.Result(Schema::Object().Required("groups", Schema::Array(GroupSchema())))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> groups = ResolveGroups(context, params["entities"]);
			if (!groups)
				return groups.GetError();
			Json result = Json::array();
			for (Entity entity : *groups)
			{
				context.Touch(entity);
				if (!LODGroupSetup::RecalculateBounds(context.GetScene(), entity))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("LODGroup of '{}': no renderer has a mesh with bounds", entity.GetName())).WithData("entity", CommandContext::EntityInfo(entity));
				result.push_back(GroupJson(context, entity));
			}
			return context.Finish(Json{ { "groups", std::move(result) } });
		});

		CommandBuilder(registry, "lod.state", "LOD levels shown")
			.Summary("The level each LOD group shows from the main camera (the Game view's), with its screen-relative height and the quality settings applied.")
			.Params(Schema::Object().Property("entities", Schema::Array(Schema::Ref("EntityRef")).MaxItems(10000).Description("Default: every LOD group of the scene.")))
			.Result(Schema::Object()
					.Required("camera", Definition("EntityInfo").Nullable())
					.Required("lodBias", Schema::Number())
					.Required("groups", Schema::Array(Schema::Object().Required("entity", Schema::Ref("EntityInfo")).Required("level", Schema::Integer().Description("-1: none (culled, or no camera)")).Required("screenRelativeHeight", Schema::Number().Nullable().Description("Times lodBias; null when the camera is at the group's reference point")))))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Scene& scene = context.GetScene();
			std::vector<Entity> groups;
			if (params.contains("entities"))
			{
				Expected<std::vector<Entity>> resolved = ResolveGroups(context, params["entities"]);
				if (!resolved)
					return resolved.GetError();
				groups = std::move(*resolved);
			}
			else
			{
				for (Entity entity : scene.GetEntitiesInHierarchyOrder())
				{
					if (entity.HasComponent<LODGroupComponent>())
						groups.push_back(entity);
				}
			}
			const Entity camera = scene.GetPrimaryCameraEntity();
			const RenderSettings& settings = Renderer::GetRenderSettings();
			Json states = Json::array();
			for (const Entity& entity : groups)
			{
				const LODGroupComponent& group = entity.GetComponent<LODGroupComponent>();
				int64_t level = -1;
				float height = 0.0f;
				if (camera)
				{
					const RenderCamera view = RenderCamera::FromComponent(camera.GetComponent<CameraComponent>(), scene.GetWorldTransform(camera), 1.0f);
					const glm::mat4 world = scene.GetWorldTransform(entity);
					height = LODSelection::ScreenRelativeHeight(group, world, view) * settings.LODBias;
					const uint32_t selected = LODSelection::EffectiveLevel(scene, entity, view, settings);
					level = selected == LODSelection::Culled ? -1 : static_cast<int64_t>(selected);
				}
				states.push_back(Json{ { "entity", CommandContext::EntityInfo(entity) }, { "level", level }, { "screenRelativeHeight", std::isfinite(height) ? JsonUtils::Number(height) : Json(nullptr) } });
			}
			return Json{ { "camera", camera ? CommandContext::EntityInfo(camera) : Json(nullptr) }, { "lodBias", JsonUtils::Number(settings.LODBias) }, { "groups", std::move(states) } };
		});
	}

}
