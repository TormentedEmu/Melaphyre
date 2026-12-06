#include "ParticleGizmos.h"

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Renderer/DebugDraw.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace Melaphyre::ParticleGizmos {

	namespace {

		constexpr float Width = 1.5f;
		constexpr int Segments = 32;

		float Finite(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		// A circle (or arc) of `radius` around the local +Y axis at height `height`, through `world`.
		size_t AddRing(const glm::mat4& world, float radius, float height, float arc, DebugDrawList& lines)
		{
			size_t added = 0;
			glm::vec3 previous(0.0f);
			for (int i = 0; i <= Segments; i++)
			{
				const float angle = arc * static_cast<float>(i) / Segments;
				const glm::vec3 point = glm::vec3(world * glm::vec4(std::cos(angle) * radius, height, std::sin(angle) * radius, 1.0f));
				if (i > 0)
				{
					lines.AddLine(previous, point, ShapeColor, Width);
					added++;
				}
				previous = point;
			}
			return added;
		}

		glm::vec3 Point(const glm::mat4& world, const glm::vec3& local)
		{
			return glm::vec3(world * glm::vec4(local, 1.0f));
		}

	}

	size_t AddShape(const ParticleSystemComponent& particles, const glm::mat4& world, DebugDrawList& lines)
	{
		const float radius = std::max(Finite(particles.ShapeRadius, 1.0f), 0.0f);
		const float arc = glm::radians(std::clamp(Finite(particles.ShapeArc, 360.0f), 0.0f, 360.0f));
		size_t added = 0;
		switch (particles.Shape)
		{
			case ParticleShape::Point:
			{
				constexpr float Arm = 0.1f;
				for (const glm::vec3 axis : { glm::vec3(Arm, 0.0f, 0.0f), glm::vec3(0.0f, Arm, 0.0f), glm::vec3(0.0f, 0.0f, Arm) })
				{
					lines.AddLine(Point(world, -axis), Point(world, axis), ShapeColor, Width);
					added++;
				}
				break;
			}
			case ParticleShape::Sphere:
			case ParticleShape::Hemisphere:
			{
				// The equator, and two meridians (half of them for the hemisphere).
				added += AddRing(world, radius, 0.0f, arc, lines);
				const float meridian = particles.Shape == ParticleShape::Sphere ? glm::two_pi<float>() : glm::pi<float>();
				for (int plane = 0; plane < 2; plane++)
				{
					glm::vec3 previous(0.0f);
					for (int i = 0; i <= Segments; i++)
					{
						const float angle = meridian * static_cast<float>(i) / Segments;
						const glm::vec3 local = plane == 0 ? glm::vec3(std::cos(angle) * radius, std::sin(angle) * radius, 0.0f) : glm::vec3(0.0f, std::sin(angle) * radius, std::cos(angle) * radius);
						const glm::vec3 point = Point(world, local);
						if (i > 0)
						{
							lines.AddLine(previous, point, ShapeColor, Width);
							added++;
						}
						previous = point;
					}
				}
				break;
			}
			case ParticleShape::Cone:
			{
				// The base, and where particles leaving its rim are one unit along their direction.
				const float angle = glm::radians(std::clamp(Finite(particles.ShapeAngle, 25.0f), 0.0f, 90.0f));
				const float length = 1.0f;
				// As the simulation tilts directions (ParticleMath): sideways by sin, up by cos.
				const float top = radius + std::sin(angle) * length;
				const float height = std::cos(angle) * length;
				added += AddRing(world, radius, 0.0f, arc, lines);
				added += AddRing(world, top, height, arc, lines);
				for (int i = 0; i < 4; i++)
				{
					const float azimuth = arc * static_cast<float>(i) / 4.0f;
					const glm::vec3 direction(std::cos(azimuth), 0.0f, std::sin(azimuth));
					lines.AddLine(Point(world, direction * radius), Point(world, direction * top + glm::vec3(0.0f, height, 0.0f)), ShapeColor, Width);
					added++;
				}
				break;
			}
			case ParticleShape::Box:
			{
				glm::vec3 size;
				for (int i = 0; i < 3; i++)
					size[i] = std::max(Finite(particles.ShapeBoxSize[i], 1.0f), 0.0f);
				const glm::vec3 half = size * 0.5f;
				std::array<glm::vec3, 8> corners;
				for (int i = 0; i < 8; i++)
					corners[i] = Point(world, glm::vec3((i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z));
				for (int i = 0; i < 8; i++)
				{
					for (int bit : { 1, 2, 4 })
					{
						if ((i & bit) == 0)
						{
							lines.AddLine(corners[i], corners[i | bit], ShapeColor, Width);
							added++;
						}
					}
				}
				break;
			}
			case ParticleShape::Circle:
				added += AddRing(world, radius, 0.0f, arc, lines);
				break;
		}
		return added;
	}

}
