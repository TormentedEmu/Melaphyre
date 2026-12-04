#pragma once

// Internal to the scripting module: the Lua and sol2 headers with the engine's configuration
// checks, and helpers shared by every Lua source file. Never include this from a public header
// (Docs/Design/Scripting.md §2.4): sol2 is expensive to compile.

#include <sol/sol.hpp>
#include <spdlog/fmt/fmt.h>

#include <string>
#include <string_view>

static_assert(LUA_VERSION_NUM == 504, "Melaphyre scripting requires Lua 5.4");

// Docs/Design/Scripting.md §2.3: these settings are part of the error-handling contract.
#if !SOL_IS_ON(SOL_USING_CXX_LUA)
	#error "sol2 must be configured with SOL_USING_CXX_LUA=1 (Lua is compiled as C++)"
#endif
#if SOL_IS_ON(SOL_PROPAGATE_EXCEPTIONS)
	#error "SOL_EXCEPTIONS_SAFE_PROPAGATION must be off: it loses C++ exception messages in protected calls"
#endif
#if SOL_IS_ON(SOL_EXCEPTIONS_CATCH_ALL)
	#error "SOL_EXCEPTIONS_CATCH_ALL must be off: Lua errors and yields are C++ exceptions"
#endif
#if SOL_IS_ON(SOL_PRINT_ERRORS)
	#error "SOL_PRINT_ERRORS must be 0: sol2 would write to std::cerr"
#endif

namespace Melaphyre {

	// Raises a Lua error with `message` (pushed verbatim: no '%' interpretation, unlike
	// luaL_error). With Lua compiled as C++ the error is a C++ exception, so the caller's frames are
	// unwound with their destructors.
	[[noreturn]] void ScriptRaiseString(lua_State* L, std::string_view message);

	template<typename... Args>
	[[noreturn]] void ScriptRaise(lua_State* L, fmt::format_string<Args...> format, Args&&... args)
	{
		ScriptRaiseString(L, fmt::format(format, std::forward<Args>(args)...));
	}

	// The string at `index` (no conversion of numbers); empty for other types.
	inline std::string_view LuaStringView(lua_State* L, int index)
	{
		size_t length = 0;
		const char* text = lua_type(L, index) == LUA_TSTRING ? lua_tolstring(L, index, &length) : nullptr;
		return text ? std::string_view(text, length) : std::string_view();
	}

	// "number", "string", ... or the __name of the value's metatable ("Vec3", "Entity").
	std::string LuaTypeName(lua_State* L, int index);

}
