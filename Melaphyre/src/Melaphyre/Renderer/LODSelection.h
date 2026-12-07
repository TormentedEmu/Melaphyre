#pragma once

#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/RenderSettings.h"
#include "Melaphyre/Scene/Components.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>

namespace Melaphyre {

	class Entity;
	class Scene;

	// LOD selection (Docs/Design/Instancing.md §5), shared by the renderer (per view), the LODGroup
	// methods scripts call (the main camera) and the editor.
	namespace LODSelection {

		// The level index of "no level": the group draws nothing.
		inline constexpr uint32_t Culled = UINT32_MAX;

		// The group's height on screen relative to the view's height, before the bias: its Size times the
		// largest axis scale of `world`, over the view height at the distance of its reference point
		// (perspective) or over the orthographic view height. Infinite at the camera's position.
		float ScreenRelativeHeight(float size, const glm::vec3& localReferencePoint, const glm::mat4& world, const RenderCamera& camera);
		float ScreenRelativeHeight(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera);

		// The level for a height on screen (already multiplied by the bias) and the levels' thresholds (at
		// most LODGroupComponent::MaxLevels are used): ForceLOD when it is set (a level past the last:
		// Culled); otherwise the first level whose threshold the height reaches, never more detailed than
		// MaximumLODLevel (a group with fewer levels uses its last), Culled below the last threshold or without
		// levels.
		uint32_t ChooseLevel(float biasedHeight, std::span<const float> thresholds, int32_t forceLOD, const RenderSettings& settings);

		// The level the group shows on its own (ChooseLevel for its height on screen).
		uint32_t SelectLevel(const LODGroupComponent& group, const glm::mat4& world, const RenderCamera& camera, const RenderSettings& settings);

		// The level `group` shows in the scene: SelectLevel, or Culled while an enclosing group (an active
		// ancestor whose levels list `group`) shows another level than the one that lists it, as the renderer
		// does. Groups that list it without being its ancestor are not considered here.
		uint32_t EffectiveLevel(Scene& scene, Entity group, const RenderCamera& camera, const RenderSettings& settings);

	}

}
