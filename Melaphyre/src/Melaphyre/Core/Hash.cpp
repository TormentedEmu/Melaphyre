#include "mppch.h"
#include "Hash.h"

namespace Melaphyre {

	uint64_t Hash::FNV1a64(std::span<const uint8_t> bytes, uint64_t seed)
	{
		uint64_t hash = seed;
		for (uint8_t byte : bytes)
		{
			hash ^= byte;
			hash *= FNV1a64Prime;
		}
		return hash;
	}

}
