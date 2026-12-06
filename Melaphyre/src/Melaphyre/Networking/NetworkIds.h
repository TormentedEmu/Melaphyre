#pragma once

#include <cstddef>
#include <optional>

namespace Melaphyre {

	// Hands out IDs from a counter (peer IDs, network IDs, transport connections): never 0 and never one
	// still in use, so a counter that wraps around after billions of IDs skips 0 (which means "none" or "the
	// server") and the live ones instead of reusing them. `inUseCount` is how many IDs are taken and
	// `inUse(id)` whether one is; nullopt only when every ID is taken.
	template<typename Id, typename InUse>
	std::optional<Id> AllocateNetworkId(Id& next, size_t inUseCount, InUse&& inUse)
	{
		// Among inUseCount + 2 consecutive candidates at most one is 0 and inUseCount are taken.
		for (size_t probe = 0; probe < inUseCount + 2; probe++)
		{
			const Id candidate = next++;
			if (candidate != 0 && !inUse(candidate))
				return candidate;
		}
		return std::nullopt;
	}

}
