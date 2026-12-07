#pragma once

#include <cstdint>
#include <vector>

namespace Melaphyre {

	// Floats as unsigned integers in the same order (negative ones flipped), for radix sorting.
	uint32_t SortableFloatBits(float value);

	// Sorts `values` by `keys` (ascending) with a stable least-significant-digit radix sort: values with
	// equal keys keep their order. Byte passes in which every key has the same digit are skipped. The scratch
	// vectors are resized and reused (no allocation once they are large enough).
	void RadixSortByKey(std::vector<uint64_t>& keys, std::vector<uint32_t>& values, std::vector<uint64_t>& keyScratch, std::vector<uint32_t>& valueScratch);

}
