#include "mppch.h"
#include "LuaSandbox.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"

namespace Melaphyre {

	namespace {

		// Standard base functions scripts may use. print, load, collectgarbage, setmetatable and
		// require are replaced by engine versions; dofile and loadfile are never available.
		constexpr std::string_view BaseWhitelist[] = {
			"assert", "error", "getmetatable", "ipairs", "next", "pairs", "pcall", "rawequal", "rawget", "rawlen",
			"rawset", "select", "tonumber", "tostring", "type", "xpcall", "warn", "_VERSION"
		};

		constexpr std::string_view Libraries[] = { "coroutine", "string", "table", "math", "utf8", "os" };

		constexpr std::string_view Wrapped[] = { "load", "collectgarbage", "setmetatable", "pcall", "xpcall" };

		constexpr std::string_view KeptOSFunctions[] = { "time", "clock", "date" };

		template<size_t N>
		bool Contains(const std::string_view (&names)[N], std::string_view name)
		{
			return std::find(std::begin(names), std::end(names), name) != std::end(names);
		}

		// load(chunk [, chunkname [, mode [, env]]]): text only, and a chunk without an explicit env
		// gets a new environment instead of the real globals.
		int Load(lua_State* L)
		{
			const int argumentCount = lua_gettop(L);
			if (!lua_isnoneornil(L, 3))
			{
				const std::string_view mode = LuaStringView(L, 3);
				if (lua_type(L, 3) != LUA_TSTRING)
					ScriptRaise(L, "bad argument #3 to 'load' (string expected, got {})", LuaTypeName(L, 3));
				if (mode.find('b') != std::string_view::npos)
					ScriptRaise(L, "load: binary chunks are not allowed in scripts");
			}
			lua_settop(L, 4);
			lua_pushliteral(L, "t");
			lua_replace(L, 3);
			if (argumentCount < 4)
			{
				LuaContext::From(L).PushNewEnvironment(L);
				lua_replace(L, 4);
			}
			lua_pushvalue(L, lua_upvalueindex(1));
			lua_insert(L, 1);
			lua_call(L, 4, LUA_MULTRET);
			return lua_gettop(L);
		}

		// collectgarbage: only the options that cannot change how the collector runs.
		int CollectGarbage(lua_State* L)
		{
			constexpr std::string_view Allowed[] = { "collect", "count", "step", "isrunning" };
			if (!lua_isnoneornil(L, 1))
			{
				const std::string_view option = LuaStringView(L, 1);
				if (lua_type(L, 1) != LUA_TSTRING || !Contains(Allowed, option))
					ScriptRaise(L, "collectgarbage option '{}' is not allowed in scripts", lua_type(L, 1) == LUA_TSTRING ? option : std::string_view(luaL_typename(L, 1)));
			}
			const int argumentCount = lua_gettop(L);
			lua_pushvalue(L, lua_upvalueindex(1));
			lua_insert(L, 1);
			lua_call(L, argumentCount, LUA_MULTRET);
			return lua_gettop(L);
		}

		// setmetatable without finalizers: __gc metamethods run outside the instruction budget (Lua
		// disables hooks while finalizers run) and possibly while the state closes. Lua marks objects
		// for finalization only when the metatable is set, so checking here is enough.
		int SetMetatable(lua_State* L)
		{
			if (lua_type(L, 2) == LUA_TTABLE)
			{
				lua_pushliteral(L, "__gc");
				const bool finalizer = lua_rawget(L, 2) != LUA_TNIL;
				lua_pop(L, 1);
				if (finalizer)
					ScriptRaise(L, "setmetatable: __gc metamethods are not allowed in scripts");
			}
			const int argumentCount = lua_gettop(L);
			lua_pushvalue(L, lua_upvalueindex(1));
			lua_insert(L, 1);
			lua_call(L, argumentCount, LUA_MULTRET);
			return lua_gettop(L);
		}

		// --- pcall and xpcall -------------------------------------------------------------------------
		// Lua's own (lbaselib.c), yieldable through the same continuation, except that while the Lua
		// debugger breaks on caught errors the call gets a message handler that stops where the error
		// was raised, before the stack unwinds (Docs/Design/LuaDebugger.md §5.3). Otherwise they cost one
		// pointer test more than Lua's.

		int FinishProtectedCall(lua_State* L, int status, lua_KContext extra)
		{
			if (status != LUA_OK && status != LUA_YIELD)
			{
				lua_pushboolean(L, 0);
				lua_pushvalue(L, -2);
				return 2;
			}
			return lua_gettop(L) - static_cast<int>(extra);
		}

		bool BreaksOnCaughtErrors(lua_State* L)
		{
			const LuaDebugger* debugger = LuaContext::From(L).GetDebugger();
			return debugger && debugger->BreaksOnCaughtErrors();
		}

		// Offers the error at index 1 to the debugger. Returns false when play stopped meanwhile: the
		// abort error then replaces it.
		bool OfferCaughtError(lua_State* L)
		{
			LuaContext& context = LuaContext::From(L);
			if (LuaDebugger* debugger = context.GetDebugger(); debugger && !LuaContext::IsAbortError(L, 1))
				debugger->OnCaughtError(context, L);
			if (!context.IsAborting())
				return true;
			lua_settop(L, 0);
			LuaContext::PushAbortError(L);
			return false;
		}

		int CaughtErrorHandler(lua_State* L)
		{
			lua_settop(L, 1);
			OfferCaughtError(L);
			return 1;
		}

		// xpcall's message handler while the debugger breaks on caught errors: the script's handler
		// (upvalue 1) runs after the stop.
		int CaughtErrorHandlerWithScriptHandler(lua_State* L)
		{
			lua_settop(L, 1);
			if (!OfferCaughtError(L))
				return 1;
			lua_pushvalue(L, lua_upvalueindex(1));
			lua_insert(L, 1);
			lua_call(L, 1, 1);
			return 1;
		}

		int Pcall(lua_State* L)
		{
			luaL_checkany(L, 1);
			if (!BreaksOnCaughtErrors(L))
			{
				lua_pushboolean(L, 1);
				lua_insert(L, 1);
				const int status = lua_pcallk(L, lua_gettop(L) - 2, LUA_MULTRET, 0, 0, &FinishProtectedCall);
				return FinishProtectedCall(L, status, 0);
			}
			const int count = lua_gettop(L); // the function and its arguments
			lua_pushcfunction(L, &CaughtErrorHandler);
			lua_pushboolean(L, 1);
			lua_rotate(L, 1, 2); // handler, true, function, arguments...
			// The answer is `true` and the results: everything above the handler (extra 1).
			const int status = lua_pcallk(L, count - 1, LUA_MULTRET, 1, 1, &FinishProtectedCall);
			return FinishProtectedCall(L, status, 1);
		}

		int Xpcall(lua_State* L)
		{
			const int count = lua_gettop(L);
			luaL_checktype(L, 2, LUA_TFUNCTION);
			if (BreaksOnCaughtErrors(L))
			{
				lua_pushvalue(L, 2);
				lua_pushcclosure(L, &CaughtErrorHandlerWithScriptHandler, 1);
				lua_replace(L, 2);
			}
			lua_pushboolean(L, 1);
			lua_pushvalue(L, 1);
			lua_rotate(L, 3, 2); // function, handler, true, function, arguments...
			// The answer is `true` and the results: everything above the function and the handler (extra 2).
			const int status = lua_pcallk(L, count - 2, LUA_MULTRET, 2, 2, &FinishProtectedCall);
			return FinishProtectedCall(L, status, 2);
		}

	}

	void LuaSandbox::OpenLibraries(lua_State* L)
	{
		static const luaL_Reg libraries[] = {
			{ LUA_GNAME, luaopen_base },
			{ LUA_COLIBNAME, luaopen_coroutine },
			{ LUA_STRLIBNAME, luaopen_string },
			{ LUA_TABLIBNAME, luaopen_table },
			{ LUA_MATHLIBNAME, luaopen_math },
			{ LUA_UTF8LIBNAME, luaopen_utf8 },
			{ LUA_OSLIBNAME, luaopen_os },
		};
		for (const luaL_Reg& library : libraries)
		{
			luaL_requiref(L, library.name, library.func, 1);
			lua_pop(L, 1);
		}

		// string.dump would expose bytecode; it is removed from the library table itself.
		lua_getglobal(L, LUA_STRLIBNAME);
		lua_pushnil(L);
		lua_setfield(L, -2, "dump");
		lua_pop(L, 1);

		// os keeps time, clock and date only.
		lua_getglobal(L, LUA_OSLIBNAME);
		std::vector<std::string> removed;
		lua_pushnil(L);
		while (lua_next(L, -2))
		{
			lua_pop(L, 1);
			if (lua_type(L, -1) == LUA_TSTRING && !Contains(KeptOSFunctions, LuaStringView(L, -1)))
				removed.emplace_back(LuaStringView(L, -1));
		}
		for (const std::string& name : removed)
		{
			lua_pushnil(L);
			lua_setfield(L, -2, name.c_str());
		}
		lua_pop(L, 1);

		// Unreachable for scripts (they never see these globals), removed anyway.
		for (const char* name : { "dofile", "loadfile" })
		{
			lua_pushnil(L);
			lua_setglobal(L, name);
		}
	}

	void LuaSandbox::Populate(lua_State* L, int sandboxIndex)
	{
		sandboxIndex = lua_absindex(L, sandboxIndex);
		for (std::string_view name : BaseWhitelist)
		{
			const std::string key(name);
			lua_getglobal(L, key.c_str());
			lua_setfield(L, sandboxIndex, key.c_str());
		}
		for (std::string_view name : Libraries)
		{
			const std::string key(name);
			lua_getglobal(L, key.c_str());
			lua_setfield(L, sandboxIndex, key.c_str());
		}

		lua_getglobal(L, "load");
		lua_pushcclosure(L, &Load, 1);
		lua_setfield(L, sandboxIndex, "load");
		lua_getglobal(L, "collectgarbage");
		lua_pushcclosure(L, &CollectGarbage, 1);
		lua_setfield(L, sandboxIndex, "collectgarbage");
		lua_getglobal(L, "setmetatable");
		lua_pushcclosure(L, &SetMetatable, 1);
		lua_setfield(L, sandboxIndex, "setmetatable");
		lua_pushcfunction(L, &Pcall);
		lua_setfield(L, sandboxIndex, "pcall");
		lua_pushcfunction(L, &Xpcall);
		lua_setfield(L, sandboxIndex, "xpcall");

		// The string metatable is shared by every string of the state: scripts may read string
		// methods through it, but cannot replace or reach it.
		lua_pushliteral(L, "");
		if (lua_getmetatable(L, -1))
		{
			lua_pushliteral(L, "string");
			lua_setfield(L, -2, "__metatable");
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}

	void LuaSandbox::PushNewEnvironment(lua_State* L, int sandboxRef)
	{
		lua_createtable(L, 0, 8);
		lua_createtable(L, 0, 2);
		lua_rawgeti(L, LUA_REGISTRYINDEX, sandboxRef);
		lua_setfield(L, -2, "__index");
		lua_pushboolean(L, 0);
		lua_setfield(L, -2, "__metatable"); // getmetatable(_ENV) == false; setmetatable fails
		lua_setmetatable(L, -2);
		lua_pushvalue(L, -1);
		lua_setfield(L, -2, "_G"); // _G is the script's own global table
	}

	int LuaSandbox::Print(lua_State* L)
	{
		LogFromScript(L, LogLevel::Info, JoinArguments(L, 1));
		return 0;
	}

	bool LuaSandbox::IsStandardName(std::string_view name)
	{
		return Contains(BaseWhitelist, name) || Contains(Libraries, name) || Contains(Wrapped, name);
	}

	std::string LuaSandbox::JoinArguments(lua_State* L, int firstArgument)
	{
		std::string text;
		const int top = lua_gettop(L);
		for (int i = firstArgument; i <= top; i++)
		{
			if (i > firstArgument)
				text.push_back('\t');
			size_t length = 0;
			const char* part = luaL_tolstring(L, i, &length);
			text.append(part, length);
			lua_pop(L, 1);
		}
		return text;
	}

	std::string LuaSandbox::CallerLocation(lua_State* L)
	{
		lua_Debug debug;
		for (int level = 1; lua_getstack(L, level, &debug); level++)
		{
			if (lua_getinfo(L, "Sl", &debug) && debug.currentline > 0)
			{
				std::string_view source = debug.source ? std::string_view(debug.source) : std::string_view();
				if (!source.empty() && (source.front() == '@' || source.front() == '='))
					source.remove_prefix(1);
				return fmt::format("{}:{}: ", source, debug.currentline);
			}
		}
		return {};
	}

	void LuaSandbox::LogFromScript(lua_State* L, LogLevel level, std::string_view text)
	{
		const std::string location = CallerLocation(L);
		switch (level)
		{
			case LogLevel::Trace: MP_TRACE("{}{}", location, text); break;
			case LogLevel::Debug: MP_TRACE("{}{}", location, text); break;
			case LogLevel::Info: MP_INFO("{}{}", location, text); break;
			case LogLevel::Warning: MP_WARN("{}{}", location, text); break;
			case LogLevel::Error: MP_ERROR("{}{}", location, text); break;
			case LogLevel::Critical: MP_CRITICAL("{}{}", location, text); break;
		}
	}

}
