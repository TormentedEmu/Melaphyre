#pragma once

#include "Melaphyre/Particles/ParticleComponents.h"

#include <glm/glm.hpp>

// Pure functions of the particle simulation (Docs/Design/Particles.md §4.4, §4.5): shape sampling and
// value noise. Deterministic: the same inputs always give the same outputs.

namespace Melaphyre::ParticleMath {

	struct ShapeSettings
	{
		ParticleShape Shape = ParticleShape::Cone;
		ParticleEmitFrom EmitFrom = ParticleEmitFrom::Volume;
		float Radius = 1.0f;
		float Angle = 0.0f; // cone half angle, radians
		float Arc = 0.0f;   // radians around the axis
		glm::vec3 BoxSize = glm::vec3(1.0f);
	};

	// A birth point and its unit direction in the shape's frame (axis +Y).
	struct ShapeSample
	{
		glm::vec3 Position = glm::vec3(0.0f);
		glm::vec3 Direction = glm::vec3(0.0f, 1.0f, 0.0f);
	};

	// `u` holds four uniform numbers in [0, 1).
	ShapeSample SampleShape(const ShapeSettings& shape, const glm::vec4& u);

	// A uniformly distributed unit vector from two uniform numbers in [0, 1).
	glm::vec3 RandomUnitVector(float u, float v);

	// Smooth value noise in [-1, 1] on an integer lattice.
	float ValueNoise(const glm::vec3& point);
	// Three decorrelated value noise samples (one per axis).
	glm::vec3 Noise3(const glm::vec3& point);

}
