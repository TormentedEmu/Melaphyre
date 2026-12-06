#pragma once

#include <cstdint>

namespace Melaphyre {

	// PCG32 (Melissa O'Neill, pcg-random.org: the "XSH RR" output on a 64-bit LCG): a small, fast generator
	// whose sequence depends only on its seed and stream, so simulations that use it repeat exactly
	// (particles, Docs/Design/Particles.md §4.6). Not for cryptography.
	class Random
	{
	public:
		Random() { Seed(0); }
		explicit Random(uint64_t seed, uint64_t stream = 0) { Seed(seed, stream); }

		// pcg32_srandom_r: the same seed and stream always give the same sequence.
		void Seed(uint64_t seed, uint64_t stream = 0)
		{
			m_State = 0;
			m_Increment = (stream << 1u) | 1u;
			NextUInt();
			m_State += seed;
			NextUInt();
		}

		uint32_t NextUInt()
		{
			const uint64_t previous = m_State;
			m_State = previous * 6364136223846793005ull + m_Increment;
			const uint32_t shifted = static_cast<uint32_t>(((previous >> 18u) ^ previous) >> 27u);
			const uint32_t rotation = static_cast<uint32_t>(previous >> 59u);
			return (shifted >> rotation) | (shifted << ((32u - rotation) & 31u));
		}

		// Uniform in [0, 1): the top 24 bits, so every value is exact in a float.
		float NextFloat() { return static_cast<float>(NextUInt() >> 8u) * (1.0f / 16777216.0f); }

		// Uniform between a and b (either order; a when they are equal).
		float Range(float a, float b) { return a + (b - a) * NextFloat(); }

		bool operator==(const Random&) const = default;
	private:
		uint64_t m_State = 0;
		uint64_t m_Increment = 1;
	};

}
