#pragma once

#include <glm/glm.hpp>

#include <cstddef>

namespace Melaphyre {

	class DebugDrawList;
	struct ParticleSystemComponent;

	// The emission shapes of selected particle systems in the Scene view (Docs/Design/Particles.md §6).
	namespace ParticleGizmos {

		inline constexpr glm::vec4 ShapeColor = glm::vec4(0.55f, 0.75f, 1.0f, 1.0f);

		// Lines of the shape of `particles` placed by `world` (its axis is the entity's +Y): spheres, a
		// hemisphere's dome and rim, a cone's base and the rays of its angle, a box's edges, a circle, or a
		// small cross for a point. Returns the number of lines added.
		size_t AddShape(const ParticleSystemComponent& particles, const glm::mat4& world, DebugDrawList& lines);

	}

}
