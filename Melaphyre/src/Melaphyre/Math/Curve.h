#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstddef>
#include <initializer_list>
#include <span>
#include <vector>

namespace Melaphyre {

	struct CurveKey
	{
		float Time = 0.0f; // 0..1
		float Value = 0.0f;

		bool operator==(const CurveKey&) const = default;
	};

	// A value over normalized time (a particle's life): keys interpolated linearly, the end values held
	// outside them (Docs/Design/Particles.md §3). An empty curve is 1 everywhere, so it multiplies nothing
	// away. Keys are always sorted by time (stable), with times in [0, 1] and finite values.
	class Curve
	{
	public:
		static constexpr size_t MaxKeys = 32;

		Curve() = default;
		// For constants in code: the keys must be valid (asserts).
		Curve(std::initializer_list<CurveKey> keys);

		// Validates and stores the keys: more than MaxKeys or a non-finite number is an error (the curve is
		// unchanged); times are clamped to [0, 1] and sorted.
		Result<void> SetKeys(std::vector<CurveKey> keys);
		const std::vector<CurveKey>& GetKeys() const { return m_Keys; }

		// Always finite, between the neighbouring keys' values.
		float Evaluate(float time) const;
		// Samples the curve at `table.size()` evenly spaced times from 0 to 1 (both included).
		void Bake(std::span<float> table) const;

		bool operator==(const Curve&) const = default;
	private:
		std::vector<CurveKey> m_Keys;
	};

}
