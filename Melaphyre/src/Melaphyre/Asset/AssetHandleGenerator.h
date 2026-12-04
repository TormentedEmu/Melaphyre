#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

#include <cstdint>
#include <random>

namespace Melaphyre {

	// Draws new asset handles. Production code uses a non-deterministic seed; tests pass a fixed seed
	// so .meta files and registries come out byte-identical. Callers check new handles against their
	// registry and draw again on a collision.
	class AssetHandleGenerator
	{
	public:
		explicit AssetHandleGenerator(uint64_t seed);
		static AssetHandleGenerator CreateNondeterministic();

		// A project handle: >= FirstUserAssetHandle with the memory bit clear.
		AssetHandle GeneratePersistent();
		// A run-time handle: the memory bit set, never 0.
		AssetHandle GenerateMemory();
	private:
		std::mt19937_64 m_Engine;
	};

}
