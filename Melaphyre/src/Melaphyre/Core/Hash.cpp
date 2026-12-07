#include "mppch.h"
#include "Hash.h"

#include <xxhash.h>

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

	uint64_t Hash::XXH3(std::span<const uint8_t> bytes)
	{
		return XXH3_64bits(bytes.data(), bytes.size());
	}

	uint64_t Hash::XXH3(std::string_view text)
	{
		return XXH3_64bits(text.data(), text.size());
	}

}
