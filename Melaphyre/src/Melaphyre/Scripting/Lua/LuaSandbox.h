#pragma once

#include "Melaphyre/Core/LogBuffer.h"

#include <string>
#include <string_view>

struct lua_State;

namespace Melaphyre {

	// The sandbox of a Lua state (Docs/Design/Scripting.md §4.3–4.4). Scripts never see the real
	// globals table (sol2 keeps its internals there): each chunk runs in its own environment whose
	// reads fall through to the Sandbox table, which holds only whitelisted standard functions,
	// sanitized libraries and the engine API.
	class LuaSandbox
	{
	public:
		// Opens base, coroutine, string, table, math, utf8 and os, then removes string.dump and every
		// os function except time, clock and date. io, debug and package are never opened.
		static void OpenLibraries(lua_State* L);

		// Fills the Sandbox table at `sandboxIndex` with the whitelisted base functions (load and
		// collectgarbage wrapped) and the libraries, and locks the string metatable. The engine
		// globals (print, require) are bound through the API binder.
		static void Populate(lua_State* L, int sandboxIndex);

		// Pushes a new environment table: reads fall through to the Sandbox, its metatable is locked
		// and its _G is the environment itself.
		static void PushNewEnvironment(lua_State* L, int sandboxRef);

		// The standard names published in the Sandbox (not part of the engine API registry).
		static bool IsStandardName(std::string_view name);

		// Joins the arguments from `firstArgument` with tabs, converting them like tostring.
		static std::string JoinArguments(lua_State* L, int firstArgument);
		// "file:line: " of the innermost Lua function calling the current native function, or "".
		static std::string CallerLocation(lua_State* L);
		// print(...): like Debug.Log.
		static int Print(lua_State* L);

		// Logs `text` from a script at `level` with the caller's location (print, Debug.Log).
		static void LogFromScript(lua_State* L, LogLevel level, std::string_view text);
	};

}
