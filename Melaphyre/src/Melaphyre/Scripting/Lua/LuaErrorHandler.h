#pragma once

#include "Melaphyre/Scripting/ScriptError.h"

#include <string>
#include <string_view>

struct lua_State;

namespace Melaphyre {

	// Turns Lua errors into ScriptErrors with full file paths, lines and tracebacks
	// (Docs/Design/Scripting.md §5.2–5.3).
	class LuaErrorHandler
	{
	public:
		// lua_pcall message handler: runs where the error was raised, before the stack unwinds. It
		// records the location and traceback in the context's pending error and returns the message.
		static int MessageHandler(lua_State* L);

		// Fills `error` after a failed lua_pcall/lua_resume with `status`; the error object is on the
		// top of `L`'s stack (not popped). Uses the location recorded by MessageHandler when there is
		// one (`useHandlerLocation`), else derives it from the message.
		static void Collect(lua_State* L, int status, bool useHandlerLocation, ScriptError& error);

		// For a coroutine that died with an error: its stack is not unwound, so the location and the
		// traceback come from the coroutine itself. The error object is on the top of `thread`.
		static void CollectFromThread(lua_State* thread, int status, ScriptError& error);

		// Location and message from a message with Lua's "<source>:<line>: " prefix (syntax errors).
		static void FromMessage(std::string_view message, ScriptError& error);

		// The traceback of `L` from `level` (1 = the function that is running), with full chunk names.
		static std::string BuildTraceback(lua_State* L, int level);

		// Message text of an error object without calling metamethods: strings, numbers, booleans and
		// nil as text, else a description of the value. Never raises; usable outside protected calls.
		static std::string MessageOf(lua_State* L, int index);
	};

}
