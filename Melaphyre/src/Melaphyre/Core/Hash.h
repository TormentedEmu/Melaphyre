#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace Melaphyre {

	// Non-cryptographic hashing, stable across platforms, builds and runs, so hashes may be stored in
	// files. FNV-1a 64 is small and constexpr (compile-time keys); XXH3-64 (xxHash 0.8.4) is ~30 times
	// faster on large inputs and is used for file contents and checksums (Docs/Design/AssetPipeline.md).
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

		static uint64_t XXH3(std::span<const uint8_t> bytes);
		static uint64_t XXH3(std::string_view text);
	};

}
