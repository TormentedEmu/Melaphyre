#pragma once

#include <cstddef>

namespace Melaphyre {

	// The allocator of a Lua state: plain malloc/realloc/free with accounting and an optional cap
	// (Docs/Design/Scripting.md §4.2). When an allocation would exceed the cap it fails; Lua then runs
	// an emergency collection, retries once and raises "not enough memory" (a script error, never a
	// crash). Frees and shrinks never fail. Lua states are used on the main thread only, so the
	// counters are plain integers.
	class LuaAllocator
	{
	public:
		explicit LuaAllocator(size_t limit = 0)
			: m_Limit(limit)
		{
		}

		LuaAllocator(const LuaAllocator&) = delete;
		LuaAllocator& operator=(const LuaAllocator&) = delete;

		// lua_Alloc: `userData` is the LuaAllocator.
		static void* Allocate(void* userData, void* block, size_t oldSize, size_t newSize);

		// Bytes currently allocated by the state, the highest value seen, and the cap (0 = none).
		size_t GetUsed() const { return m_Used; }
		size_t GetPeak() const { return m_Peak; }
		size_t GetLimit() const { return m_Limit; }
		void SetLimit(size_t limit) { m_Limit = limit; }
	private:
		size_t m_Limit = 0;
		size_t m_Used = 0;
		size_t m_Peak = 0;
	};

}
