#include "mppch.h"
#include "LODSelection.h"

#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <array>
#include <cmath>
#include <limits>

namespace Melaphyre::LODSelection {

	static_assert(RenderSettings::MaxLODLevels == LODGroupComponent::MaxLevels, "Graphics.maximumLODLevel covers every level");

	namespace {

		// Enclosing groups deeper than this are not followed (a hierarchy is never this deep in practice).
		constexpr uint32_t MaxEnclosingGroups = 64;

		bool IsActiveGroup(const Entity& entity)
		{
			const WorldTransformComponent* world = entity.TryGetComponent<WorldTransformComponent>();
			return world && world->ActiveInHierarchy;
		}

		// The level of `group` that lists `member`, or Culled.
		uint32_t LevelListing(const LODGroupComponent& group, UUID member)
		{
			const uint32_t count = static_cast<uint32_t>(std::min<size_t>(group.Levels.size(), LODGroupComponent::MaxLevels));
			for (uint32_t level = 0; level < count; level++)
			{
				for (UUID renderer : group.Levels[level].Renderers)
				{
					if (renderer == member)
						return level;
				}
			}
			return Culled;
		}

	}

	float ScreenRelativeHeight(float size, const glm::vec3& localReferencePoint, const glm::mat4& world, const RenderCamera& camera)
	{
		// The world size: the local size times the largest axis scale (Unity's lossy scale rule).
		const float scaleSquared = std::max({ glm::dot(glm::vec3(world[0]), glm::vec3(world[0])), glm::dot(glm::vec3(world[1]), glm::vec3(world[1])), glm::dot(glm::vec3(world[2]), glm::vec3(world[2])) });
		const float scale = std::sqrt(scaleSquared);
		const float worldSize = (std::isfinite(size) ? std::max(size, 0.0f) : 0.0f) * (std::isfinite(scale) ? scale : 0.0f);
		if (camera.Orthographic)
		{
			const float viewHeight = 2.0f * camera.OrthographicSize;
			return viewHeight > 0.0f && std::isfinite(viewHeight) ? worldSize / viewHeight : 0.0f;
		}
		const glm::vec3 reference = glm::vec3(world * glm::vec4(localReferencePoint, 1.0f));
		const float distance = glm::length(reference - camera.Position);
		if (!std::isfinite(distance))
			return 0.0f;
		const float viewHeight = 2.0f * distance * camera.GetTanHalfFovY();
		if (!(viewHeight > 0.0f))
			return std::numeric_limits<float>::infinity();
		return worldSize / viewHeight;
	}

	float ScreenRelativeHeight(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera)
	{
		return ScreenRelativeHeight(group.Size, group.LocalReferencePoint, world, camera);
	}

	uint32_t ChooseLevel(float biasedHeight, std::span<const float> thresholds, int32_t forceLOD, const RenderSettings& settings)
	{
		const uint32_t count = static_cast<uint32_t>(std::min<size_t>(thresholds.size(), LODGroupComponent::MaxLevels));
		if (count == 0)
			return Culled;
		if (forceLOD >= 0)
			return static_cast<uint32_t>(forceLOD) < count ? static_cast<uint32_t>(forceLOD) : Culled;
		uint32_t level = Culled;
		for (uint32_t index = 0; index < count; index++)
		{
			// NaN thresholds never match; a group whose heights do not decrease shows the first level reached.
			if (biasedHeight >= thresholds[index])
			{
				level = index;
				break;
			}
		}
		if (level == Culled)
			return Culled;
		return std::max(level, std::min(settings.MaximumLODLevel, count - 1));
	}

	uint32_t SelectLevel(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera, const RenderSettings& settings)
	{
		std::array<float, LODGroupComponent::MaxLevels> thresholds{};
		const size_t count = std::min<size_t>(group.Levels.size(), LODGroupComponent::MaxLevels);
		for (size_t level = 0; level < count; level++)
			thresholds[level] = group.Levels[level].ScreenRelativeHeight;
		const float height = group.ForceLOD >= 0 ? 0.0f : ScreenRelativeHeight(group, world, camera) * settings.LODBias;
		return ChooseLevel(height, std::span<const float>(thresholds.data(), count), group.ForceLOD, settings);
	}

	uint32_t EffectiveLevel(Scene& scene, Entity group, const RenderCamera& camera, const RenderSettings& settings)
	{
		const LODGroupComponent* component = group ? group.TryGetComponent<LODGroupComponent>() : nullptr;
		if (!component)
			return Culled;
		// Walk up: the nearest active ancestor group that lists the current group decides whether it may show.
		Entity member = group;
		std::array<std::pair<Entity, uint32_t>, MaxEnclosingGroups> chain;
		size_t depth = 0;
		for (Entity ancestor = group.GetParent(); ancestor && depth < chain.size(); ancestor = ancestor.GetParent())
		{
			const LODGroupComponent* enclosing = ancestor.TryGetComponent<LODGroupComponent>();
			if (!enclosing || !IsActiveGroup(ancestor))
				continue;
			const uint32_t listing = LevelListing(*enclosing, member.GetUUID());
			if (listing == Culled)
				continue;
			chain[depth++] = { ancestor, listing };
			member = ancestor;
		}
		// From the outermost group in: each must show the level that lists the next.
		for (size_t i = depth; i-- > 0;)
		{
			const auto& [enclosing, listing] = chain[i];
			if (SelectLevel(enclosing.GetComponent<LODGroupComponent>(), scene.GetWorldTransform(enclosing), camera, settings) != listing)
				return Culled;
		}
		return SelectLevel(*component, scene.GetWorldTransform(group), camera, settings);
	}

}
