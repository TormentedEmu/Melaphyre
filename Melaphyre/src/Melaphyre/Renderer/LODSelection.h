#pragma once

#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/RenderSettings.h"
#include "Melaphyre/Scene/Components.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace Melaphyre {

	// LOD selection (Docs/Design/Instancing.md §5), shared by the renderer (per view), the LODGroup
	// methods scripts call (the main camera) and the editor.
	namespace LODSelection {

		// The level index of "no level": the group draws nothing.
		inline constexpr uint32_t Culled = UINT32_MAX;

		// The group's height on screen relative to the view's height, before the bias: its Size times the
		// largest axis scale of `world`, over the view height at the distance of its reference point
		// (perspective) or over the orthographic view height. Infinite at the camera's position.
		float ScreenRelativeHeight(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera);

		// The level the group shows: ForceLOD when it is set (a level past the last: Culled); otherwise the
		// first level whose ScreenRelativeHeight the biased height reaches, never more detailed than
		// MaximumLODLevel (a group with fewer levels uses its last), Culled below the last level's height or
		// without levels.
		uint32_t SelectLevel(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera, const RenderSettings& settings);

	}

}
