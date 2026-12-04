#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace Melaphyre {

	// Non-cryptographic hashing: FNV-1a, 64-bit. Stable across platforms, builds and runs, so hashes
	// may be stored in files. The string overload is constexpr for compile-time keys.
	class Hash
	{
	public:
		static constexpr uint64_t FNV1a64OffsetBasis = 0xcbf29ce484222325ull;
		static constexpr uint64_t FNV1a64Prime = 0x00000100000001b3ull;

		static constexpr uint64_t FNV1a64(std::string_view text, uint64_t seed = FNV1a64OffsetBasis)
		{
			uint64_t hash = seed;
			for (char character : text)
			{
				hash ^= static_cast<uint8_t>(character);
				hash *= FNV1a64Prime;
			}
			return hash;
		}

		static uint64_t FNV1a64(std::span<const uint8_t> bytes, uint64_t seed = FNV1a64OffsetBasis);
	};

}
