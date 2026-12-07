#pragma once

#include "Melaphyre/Core/Result.h"

#include <functional>
#include <string_view>
#include <vector>

struct lua_State;

namespace Melaphyre {

	// The two things the Lua debugger needs that Lua's public API cannot answer. This is the only
	// part of the engine that reads Lua's private structures (lstate.h, lobject.h): they belong to the
	// vendored Lua 5.4.9 and must be checked again when it is upgraded (Docs/Design/LuaDebugger.md §9).
	class LuaInternals
	{
	public:
		// Calls `function` for every thread of L's state: the main thread first, then every coroutine
		// the collector still holds (running, suspended, finished or dead). Hooks are per thread and a
		// new thread copies its creator's hook, so changing the debugger's hook mask means visiting
		// every existing thread. Must not run while the collector is inside a step (it never is between
		// API calls on the main thread).
		static void ForEachThread(lua_State* L, const std::function<void(lua_State* thread)>& function);

		// The lines of `source` (Lua text) that hold code, sorted and unique: the lines of every
		// instruction of the main chunk and of every function nested in it, the set the line hook
		// reports (Lua's own "activelines" for one function, extended to the whole file). A syntax
		// error is returned as the error. Compiles in a scratch state: nothing runs.
		static Result<std::vector<int>> CollectCodeLines(std::string_view source, std::string_view chunkName);
	};

}
