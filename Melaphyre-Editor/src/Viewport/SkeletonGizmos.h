#pragma once

#include <glm/glm.hpp>

#include <cstddef>

namespace Melaphyre {

	class DebugDrawList;
	class Entity;
	class Scene;

	// The bones of skinned characters in the Scene view (Docs/Design/Animation.md §11).
	namespace SkeletonGizmos {

		inline constexpr glm::vec4 BoneColor = glm::vec4(0.45f, 0.85f, 1.0f, 1.0f);
		inline constexpr float BoneWidth = 2.0f;

		// Lines from each bone to its parent bone, at the bones' current world matrices (so an animation
		// preview shows) and over the meshes they sit in: a skinned renderer's skeleton, or for an Animator
		// the skeletons of every skinned renderer below it. Returns the number of lines added.
		size_t AddBones(Scene& scene, const Entity& entity, DebugDrawList& lines);

	}

}
