#include "mppch.h"
#include "UUID.h"

#include <limits>
#include <random>

namespace Melaphyre {

	static uint64_t GenerateIdentifier()
	{
		// One engine per thread, so concurrent generation needs no lock. Each engine is seeded with
		// 256 bits of entropy, so independent processes do not share a seed.
		thread_local std::mt19937_64 s_Engine = [] {
			std::random_device device;
			std::seed_seq seed{ device(), device(), device(), device(), device(), device(), device(), device() };
			return std::mt19937_64(seed);
		}();

		std::uniform_int_distribution<uint64_t> distribution(1, std::numeric_limits<uint64_t>::max());
		return distribution(s_Engine);
	}

	UUID::UUID()
		: m_Value(GenerateIdentifier())
	{
	}

}
