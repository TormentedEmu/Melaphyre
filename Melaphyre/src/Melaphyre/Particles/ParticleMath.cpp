#include "mppch.h"
#include "ParticleMath.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace Melaphyre::ParticleMath {

	namespace {

		// A point on the unit circle of the XZ plane at `azimuth` radians from +X towards +Z.
		glm::vec3 Around(float azimuth)
		{
			return glm::vec3(std::cos(azimuth), 0.0f, std::sin(azimuth));
		}

		// A direction at `polar` radians from +Y, turned `azimuth` radians around it.
		glm::vec3 Tilted(float polar, float azimuth)
		{
			const float sine = std::sin(polar);
			return glm::vec3(sine * std::cos(azimuth), std::cos(polar), sine * std::sin(azimuth));
		}

		ShapeSample SampleBox(const glm::vec3& size, ParticleEmitFrom emitFrom, const glm::vec4& u)
		{
			ShapeSample sample;
			const glm::vec3 extent = glm::max(size, glm::vec3(0.0f));
			if (emitFrom == ParticleEmitFrom::Volume)
			{
				sample.Position = (glm::vec3(u.x, u.y, u.z) - 0.5f) * extent;
				return sample;
			}
			// A face picked by area (opposite faces share their axis' area), then a point on it.
			const glm::vec3 areas(extent.y * extent.z, extent.x * extent.z, extent.x * extent.y);
			const float total = areas.x + areas.y + areas.z;
			if (total <= 0.0f)
				return sample;
			float pick = u.w * total;
			int axis = 2;
			if (pick < areas.x)
				axis = 0;
			else if (pick < areas.x + areas.y)
			{
				axis = 1;
				pick -= areas.x;
			}
			else
				pick -= areas.x + areas.y;
			const float side = pick < areas[axis] * 0.5f ? -0.5f : 0.5f;
			const int first = (axis + 1) % 3;
			const int second = (axis + 2) % 3;
			sample.Position[axis] = side * extent[axis];
			sample.Position[first] = (u.x - 0.5f) * extent[first];
			sample.Position[second] = (u.y - 0.5f) * extent[second];
			return sample;
		}

		uint32_t Hash(int64_t x, int64_t y, int64_t z)
		{
			// A 64-bit mix of the lattice coordinates (SplitMix64's finalizer).
			uint64_t h = (static_cast<uint64_t>(x) * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(y) * 0xC2B2AE3D27D4EB4Full) ^ (static_cast<uint64_t>(z) * 0x165667B19E3779F9ull);
			h ^= h >> 30u;
			h *= 0xBF58476D1CE4E5B9ull;
			h ^= h >> 27u;
			h *= 0x94D049BB133111EBull;
			h ^= h >> 31u;
			return static_cast<uint32_t>(h);
		}

		float Lattice(int64_t x, int64_t y, int64_t z)
		{
			return static_cast<float>(Hash(x, y, z) >> 8u) * (2.0f / 16777215.0f) - 1.0f;
		}

	}

	ShapeSample SampleShape(const ShapeSettings& shape, const glm::vec4& u)
	{
		const float radius = std::max(shape.Radius, 0.0f);
		const float arc = std::clamp(shape.Arc, 0.0f, glm::two_pi<float>());
		const float azimuth = u.x * arc;
		const bool surface = shape.EmitFrom == ParticleEmitFrom::Surface;
		ShapeSample sample;
		switch (shape.Shape)
		{
			case ParticleShape::Point:
				break;
			case ParticleShape::Sphere:
			case ParticleShape::Hemisphere:
			{
				// Uniform on the sphere: the height is uniform (Archimedes); the upper half for hemispheres.
				const float height = shape.Shape == ParticleShape::Sphere ? 1.0f - 2.0f * u.y : u.y;
				const float ring = std::sqrt(std::max(0.0f, 1.0f - height * height));
				sample.Direction = glm::vec3(ring * std::cos(azimuth), height, ring * std::sin(azimuth));
				const float distance = surface ? radius : radius * std::cbrt(u.z);
				sample.Position = sample.Direction * distance;
				break;
			}
			case ParticleShape::Cone:
			{
				const float angle = std::clamp(shape.Angle, 0.0f, glm::half_pi<float>());
				const float fraction = surface ? 1.0f : std::sqrt(u.y);
				sample.Position = Around(azimuth) * (fraction * radius);
				if (radius > 0.0f)
				{
					// Unity's cone: the further from the centre, the more the direction leans outwards.
					sample.Direction = Tilted(fraction * angle, azimuth);
				}
				else
				{
					// A point source: directions spread uniformly over the cone's cap (or on its rim).
					const float cosine = surface ? std::cos(angle) : 1.0f - u.y * (1.0f - std::cos(angle));
					sample.Direction = Tilted(std::acos(std::clamp(cosine, -1.0f, 1.0f)), azimuth);
				}
				break;
			}
			case ParticleShape::Box:
				sample = SampleBox(shape.BoxSize, shape.EmitFrom, u);
				break;
			case ParticleShape::Circle:
			{
				const float fraction = surface ? 1.0f : std::sqrt(u.y);
				sample.Direction = Around(azimuth);
				sample.Position = sample.Direction * (fraction * radius);
				break;
			}
		}
		return sample;
	}

	glm::vec3 RandomUnitVector(float u, float v)
	{
		const float height = 1.0f - 2.0f * u;
		const float ring = std::sqrt(std::max(0.0f, 1.0f - height * height));
		const float azimuth = v * glm::two_pi<float>();
		return glm::vec3(ring * std::cos(azimuth), height, ring * std::sin(azimuth));
	}

	float ValueNoise(const glm::vec3& point)
	{
		// Far coordinates are folded back: they only need to stay noisy, and the casts must not overflow.
		constexpr float Limit = 1.0e9f;
		const glm::vec3 p = glm::clamp(point, glm::vec3(-Limit), glm::vec3(Limit));
		const glm::vec3 cell = glm::floor(p);
		const glm::vec3 f = p - cell;
		const glm::vec3 s = f * f * (3.0f - 2.0f * f);
		static_assert((NoisePeriodCells & (NoisePeriodCells - 1)) == 0, "the period is a power of two (a mask)");
		constexpr int64_t PeriodMask = NoisePeriodCells - 1;
		const int64_t x = static_cast<int64_t>(cell.x);
		const int64_t y = static_cast<int64_t>(cell.y) & PeriodMask; // two's complement: negative cells wrap too
		const int64_t y1 = (y + 1) & PeriodMask;
		const int64_t z = static_cast<int64_t>(cell.z);
		const float x00 = glm::mix(Lattice(x, y, z), Lattice(x + 1, y, z), s.x);
		const float x10 = glm::mix(Lattice(x, y1, z), Lattice(x + 1, y1, z), s.x);
		const float x01 = glm::mix(Lattice(x, y, z + 1), Lattice(x + 1, y, z + 1), s.x);
		const float x11 = glm::mix(Lattice(x, y1, z + 1), Lattice(x + 1, y1, z + 1), s.x);
		return glm::mix(glm::mix(x00, x10, s.y), glm::mix(x01, x11, s.y), s.z);
	}

	glm::vec3 Noise3(const glm::vec3& point)
	{
		return glm::vec3(ValueNoise(point), ValueNoise(point + glm::vec3(31.416f, 47.853f, 12.679f)), ValueNoise(point + glm::vec3(-21.734f, 9.271f, 63.118f)));
	}

}
