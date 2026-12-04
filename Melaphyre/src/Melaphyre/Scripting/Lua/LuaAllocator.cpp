#include "mppch.h"
#include "LuaAllocator.h"

#include <cstdlib>

namespace Melaphyre {

	void* LuaAllocator::Allocate(void* userData, void* block, size_t oldSize, size_t newSize)
	{
		LuaAllocator& allocator = *static_cast<LuaAllocator*>(userData);
		// For new blocks Lua passes the object's type tag in oldSize, not a size.
		const size_t currentSize = block ? oldSize : 0;
		if (newSize == 0)
		{
			allocator.m_Used -= currentSize;
			std::free(block);
			return nullptr;
		}

		// Only growth may fail: Lua treats a failed shrink of some structures as fatal.
		if (newSize > currentSize && allocator.m_Limit != 0 && allocator.m_Used - currentSize + newSize > allocator.m_Limit)
			return nullptr;

		void* result = std::realloc(block, newSize);
		if (!result)
			return nullptr;
		allocator.m_Used = allocator.m_Used - currentSize + newSize;
		allocator.m_Peak = std::max(allocator.m_Peak, allocator.m_Used);
		return result;
	}

}
