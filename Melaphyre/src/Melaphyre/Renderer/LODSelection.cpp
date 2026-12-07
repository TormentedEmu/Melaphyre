#include "mppch.h"
#include "LODSelection.h"

#include <cmath>
#include <limits>

namespace Melaphyre::LODSelection {

	static_assert(RenderSettings::MaxLODLevels == LODGroupComponent::MaxLevels, "Graphics.maximumLODLevel covers every level");

	float ScreenRelativeHeight(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera)
	{
		// The world size: the local size times the largest axis scale (Unity's lossy scale rule).
		const float scale = std::max({ glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2])) });
		const float size = (std::isfinite(group.Size) ? std::max(group.Size, 0.0f) : 0.0f) * (std::isfinite(scale) ? scale : 0.0f);
		if (camera.Orthographic)
		{
			const float viewHeight = 2.0f * camera.OrthographicSize;
			return viewHeight > 0.0f && std::isfinite(viewHeight) ? size / viewHeight : 0.0f;
		}
		const glm::vec3 reference = glm::vec3(world * glm::vec4(group.LocalReferencePoint, 1.0f));
		const float distance = glm::length(reference - camera.Position);
		if (!std::isfinite(distance))
			return 0.0f;
		const float viewHeight = 2.0f * distance * camera.GetTanHalfFovY();
		if (!(viewHeight > 0.0f))
			return std::numeric_limits<float>::infinity();
		return size / viewHeight;
	}

	uint32_t SelectLevel(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera, const RenderSettings& settings)
	{
		const uint32_t count = static_cast<uint32_t>(std::min<size_t>(group.Levels.size(), LODGroupComponent::MaxLevels));
		if (count == 0)
			return Culled;
		if (group.ForceLOD >= 0)
			return static_cast<uint32_t>(group.ForceLOD) < count ? static_cast<uint32_t>(group.ForceLOD) : Culled;

		const float height = ScreenRelativeHeight(group, world, camera) * settings.LODBias;
		uint32_t level = Culled;
		for (uint32_t index = 0; index < count; index++)
		{
			// NaN thresholds never match; a group whose heights do not decrease shows the first level reached.
			if (height >= group.Levels[index].ScreenRelativeHeight)
			{
				level = index;
				break;
			}
		}
		if (level == Culled)
			return Culled;
		return std::max(level, std::min(settings.MaximumLODLevel, count - 1));
	}

}
