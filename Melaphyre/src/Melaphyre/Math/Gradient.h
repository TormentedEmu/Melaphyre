#pragma once

#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <initializer_list>
#include <span>
#include <vector>

namespace Melaphyre {

	struct GradientKey
	{
		float Time = 0.0f;                    // 0..1
		glm::vec4 Color = glm::vec4(1.0f);    // RGBA, sRGB like every engine colour

		bool operator==(const GradientKey&) const = default;
	};

	// A colour over normalized time (a particle's life): keys blended linearly in sRGB space, the end
	// colours held outside them (Docs/Design/Particles.md §3). An empty gradient is opaque white. Keys
	// are always sorted by time (stable), with times in [0, 1] and colour channels in [0, 1].
	class Gradient
	{
	public:
		static constexpr size_t MaxKeys = 32;

		Gradient() = default;
		// For constants in code: the keys must be valid (asserts).
		Gradient(std::initializer_list<GradientKey> keys);

		// Validates and stores the keys: more than MaxKeys or a non-finite number is an error (the gradient
		// is unchanged); times and channels are clamped to [0, 1] and the keys sorted by time.
		Result<void> SetKeys(std::vector<GradientKey> keys);
		const std::vector<GradientKey>& GetKeys() const { return m_Keys; }

		glm::vec4 Evaluate(float time) const;
		// Samples the gradient at `table.size()` evenly spaced times from 0 to 1 (both included).
		void Bake(std::span<glm::vec4> table) const;

		bool operator==(const Gradient&) const = default;
	private:
		std::vector<GradientKey> m_Keys;
	};

}
