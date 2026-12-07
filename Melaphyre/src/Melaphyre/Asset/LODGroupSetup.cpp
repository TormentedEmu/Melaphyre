#include "mppch.h"
#include "LODGroupSetup.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <charconv>
#include <cmath>
#include <map>

namespace Melaphyre::LODGroupSetup {

	namespace {

		bool IsFinite(const glm::mat4& matrix)
		{
			for (int column = 0; column < 4; column++)
			{
				for (int row = 0; row < 4; row++)
				{
					if (!std::isfinite(matrix[column][row]))
						return false;
				}
			}
			return true;
		}

		AssetHandle MeshOf(Entity entity)
		{
			if (const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>())
				return renderer->Mesh;
			if (const SkinnedMeshRendererComponent* renderer = entity.TryGetComponent<SkinnedMeshRendererComponent>())
				return renderer->Mesh;
			return 0;
		}

		constexpr uint32_t MaxNestingDepth = 16;

		bool IsRenderer(Entity entity)
		{
			return entity.HasComponent<MeshRendererComponent>() || entity.HasComponent<SkinnedMeshRendererComponent>();
		}

		// Two or more children named "<name>_LOD<n>" with different n (BuildFromChildNames makes a group).
		bool HasLODChildren(Entity entity)
		{
			int32_t first = -1;
			for (const Entity& child : entity.GetChildren())
			{
				const int32_t level = ParseLODSuffix(child.GetName());
				if (level < 0)
					continue;
				if (first < 0)
					first = level;
				else if (level != first)
					return true;
			}
			return false;
		}

		// Whether `entity` is a LOD group, or gets one from its children's names when a model is instantiated.
		bool IsGroup(Entity entity)
		{
			return entity.HasComponent<LODGroupComponent>() || HasLODChildren(entity);
		}

		// The renderers in an entity's subtree, parents first. An entity that is (or will be made) a LOD group
		// of its own is listed instead of its subtree: the enclosing level culls it while hidden, and its own
		// group picks among its levels.
		void CollectRenderers(Entity root, std::vector<UUID>& renderers)
		{
			std::vector<Entity> stack = { root };
			size_t visited = 0;
			while (!stack.empty() && visited++ <= root.GetScene()->GetEntityCount())
			{
				const Entity entity = stack.back();
				stack.pop_back();
				if (IsGroup(entity))
				{
					renderers.push_back(entity.GetUUID());
					continue;
				}
				if (IsRenderer(entity))
					renderers.push_back(entity.GetUUID());
				const std::vector<Entity> children = entity.GetChildren();
				stack.insert(stack.end(), children.rbegin(), children.rend());
			}
		}

		// Expands `bounds` (in the group's space) by the meshes a level entry draws: a renderer's mesh, and
		// for a nested group every level's.
		void AddBounds(Scene& scene, Entity entry, const glm::mat4& toGroup, AABB& bounds, uint32_t depth)
		{
			const AssetHandle handle = MeshOf(entry);
			if (static_cast<uint64_t>(handle) != 0)
			{
				const Ref<StaticMesh> mesh = AssetManager::GetAsset<StaticMesh>(handle);
				if (mesh && mesh->GetBounds().IsValid())
				{
					const AABB local = mesh->GetBounds().Transformed(toGroup * scene.GetWorldTransform(entry));
					if (std::isfinite(local.Min.x) && std::isfinite(local.Max.x))
						bounds.Expand(local);
				}
			}
			// Nested groups (a cycle of listings stops at the depth limit).
			const LODGroupComponent* nested = entry.TryGetComponent<LODGroupComponent>();
			if (!nested || depth >= MaxNestingDepth)
				return;
			for (const LODLevel& level : nested->Levels)
			{
				for (UUID id : level.Renderers)
				{
					if (const Entity renderer = scene.GetEntityByUUID(id))
						AddBounds(scene, renderer, toGroup, bounds, depth + 1);
				}
			}
		}

	}

	bool RecalculateBounds(Scene& scene, Entity group)
	{
		LODGroupComponent* component = group ? group.TryGetComponent<LODGroupComponent>() : nullptr;
		if (!component)
			return false;
		const glm::mat4 groupWorld = scene.GetWorldTransform(group);
		const glm::mat4 toGroup = glm::inverse(groupWorld);
		if (!IsFinite(toGroup))
			return false;

		AABB bounds;
		for (const LODLevel& level : component->Levels)
		{
			for (UUID id : level.Renderers)
			{
				if (const Entity renderer = scene.GetEntityByUUID(id))
					AddBounds(scene, renderer, toGroup, bounds, 0);
			}
		}
		if (!bounds.IsValid())
			return false;
		const glm::vec3 size = bounds.GetSize();
		component->LocalReferencePoint = bounds.GetCenter();
		component->Size = std::max({ size.x, size.y, size.z, 0.0001f });
		return true;
	}

	int32_t ParseLODSuffix(std::string_view name)
	{
		const size_t underscore = name.rfind('_');
		if (underscore == std::string_view::npos || name.size() - underscore < 5)
			return -1;
		const std::string_view tag = name.substr(underscore + 1, 3);
		const bool lod = (tag[0] == 'L' || tag[0] == 'l') && (tag[1] == 'O' || tag[1] == 'o') && (tag[2] == 'D' || tag[2] == 'd');
		const std::string_view digits = name.substr(underscore + 4);
		if (!lod || digits.empty() || digits.size() > 2)
			return -1;
		int32_t level = -1;
		const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), level);
		if (error != std::errc() || end != digits.data() + digits.size())
			return -1;
		return level;
	}

	float DefaultScreenRelativeHeight(uint32_t level, uint32_t levelCount)
	{
		if (level + 1 >= levelCount)
			return 0.01f;
		return std::ldexp(0.5f, -static_cast<int>(level));
	}

	std::optional<LODGroupComponent> BuildFromChildNames(Entity parent)
	{
		if (!parent)
			return std::nullopt;
		// Level number -> the children named for it, in sibling order.
		std::map<int32_t, std::vector<Entity>> byLevel;
		for (const Entity& child : parent.GetChildren())
		{
			const int32_t level = ParseLODSuffix(child.GetName());
			if (level >= 0)
				byLevel[level].push_back(child);
		}
		if (byLevel.size() < 2)
			return std::nullopt;

		LODGroupComponent group;
		for (const auto& [number, children] : byLevel)
		{
			// Levels past the last one a group holds join it, so none of their renderers draws at every distance.
			if (group.Levels.size() == LODGroupComponent::MaxLevels)
				MP_CORE_WARN("'{}': more than {} LOD levels; the renderers of _LOD{} join the last level", parent.GetName(), LODGroupComponent::MaxLevels, number);
			LODLevel& level = group.Levels.size() == LODGroupComponent::MaxLevels ? group.Levels.back() : group.Levels.emplace_back();
			for (const Entity& child : children)
				CollectRenderers(child, level.Renderers);
		}
		const uint32_t count = static_cast<uint32_t>(group.Levels.size());
		for (uint32_t index = 0; index < count; index++)
			group.Levels[index].ScreenRelativeHeight = DefaultScreenRelativeHeight(index, count);
		return group;
	}

	bool AddFromChildNames(Scene& scene, Entity parent)
	{
		if (!parent || parent.HasComponent<LODGroupComponent>())
			return false;
		std::optional<LODGroupComponent> group = BuildFromChildNames(parent);
		if (!group)
			return false;
		parent.AddComponent<LODGroupComponent>(std::move(*group));
		RecalculateBounds(scene, parent);
		return true;
	}

}
