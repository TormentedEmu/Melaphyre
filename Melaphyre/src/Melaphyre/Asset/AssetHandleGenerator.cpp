#include "mppch.h"
#include "AssetHandleGenerator.h"

namespace Melaphyre {

	AssetHandleGenerator::AssetHandleGenerator(uint64_t seed)
		: m_Engine(seed)
	{
	}

	AssetHandleGenerator AssetHandleGenerator::CreateNondeterministic()
	{
		std::random_device device;
		const uint64_t seed = (static_cast<uint64_t>(device()) << 32) ^ static_cast<uint64_t>(device()) ^
			static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
		return AssetHandleGenerator(seed);
	}

	AssetHandle AssetHandleGenerator::GeneratePersistent()
	{
		while (true)
		{
			const uint64_t value = m_Engine() & ~MemoryAssetHandleBit;
			if (value >= FirstUserAssetHandle)
				return AssetHandle(value);
		}
	}

	AssetHandle AssetHandleGenerator::GenerateMemory()
	{
		return AssetHandle(m_Engine() | MemoryAssetHandleBit);
	}

}
