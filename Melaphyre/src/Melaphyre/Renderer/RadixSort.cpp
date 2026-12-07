#include "mppch.h"
#include "RadixSort.h"

#include <array>
#include <bit>

namespace Melaphyre {

	uint32_t SortableFloatBits(float value)
	{
		const uint32_t bits = std::bit_cast<uint32_t>(value);
		return (bits & 0x80000000u) != 0 ? ~bits : bits | 0x80000000u;
	}

	void RadixSortByKey(std::vector<uint64_t>& keys, std::vector<uint32_t>& values, std::vector<uint64_t>& keyScratch, std::vector<uint32_t>& valueScratch)
	{
		MP_CORE_ASSERT(keys.size() == values.size(), "RadixSortByKey: every key needs a value");
		const size_t count = keys.size();
		if (count < 2)
			return;
		keyScratch.resize(count);
		valueScratch.resize(count);
		// Digits that are the same in every key leave the order as it is: skip their passes.
		uint64_t varying = 0;
		for (uint64_t key : keys)
			varying |= key ^ keys[0];
		for (uint32_t shift = 0; shift < 64; shift += 8)
		{
			if (((varying >> shift) & 0xFFu) == 0)
				continue;
			std::array<uint32_t, 257> offsets = {};
			for (uint64_t key : keys)
				offsets[((key >> shift) & 0xFFu) + 1]++;
			for (size_t bucket = 1; bucket < offsets.size(); bucket++)
				offsets[bucket] += offsets[bucket - 1];
			for (size_t i = 0; i < count; i++)
			{
				const uint32_t target = offsets[(keys[i] >> shift) & 0xFFu]++;
				keyScratch[target] = keys[i];
				valueScratch[target] = values[i];
			}
			keys.swap(keyScratch);
			values.swap(valueScratch);
		}
	}

}
