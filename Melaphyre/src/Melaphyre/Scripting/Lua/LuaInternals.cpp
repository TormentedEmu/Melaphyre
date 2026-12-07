#include "mppch.h"
#include "LuaInternals.h"

#include <lauxlib.h>
#include <lua.h>

// Lua's private headers (see LuaInternals.h): compiled as C++ like the library itself.
#include <ldebug.h>
#include <lobject.h>
#include <lstate.h>

// The structures read below are Lua 5.4.9's. Upgrading Lua: check every field used in this file against
// the new lstate.h, lobject.h and ldebug.h (Docs/Design/LuaDebugger.md §9, Melaphyre/vendor/README.md),
// then update this version.
static_assert(LUA_VERSION_RELEASE_NUM == 50409, "LuaInternals reads Lua 5.4.9's private structures: check them against this Lua version");

#include <algorithm>
#include <memory>
#include <string>

namespace Melaphyre {

	namespace {

		// A scratch state for compiling, closed on every path.
		struct ScratchStateCloser
		{
			void operator()(lua_State* L) const { lua_close(L); }
		};

		std::string_view WithoutByteOrderMark(std::string_view source)
		{
			if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF && static_cast<unsigned char>(source[1]) == 0xBB && static_cast<unsigned char>(source[2]) == 0xBF)
				source.remove_prefix(3);
			return source;
		}

		// Like ldebug.c's collectvalidlines: the line of every instruction, except the VARARGPREP that
		// starts a vararg function (it runs before hooks are called).
		void CollectProtoLines(const Proto* proto, std::vector<int>& lines, int depth)
		{
			const int first = proto->is_vararg ? 1 : 0;
			for (int pc = first; pc < proto->sizelineinfo; pc++)
			{
				const int line = luaG_getfuncline(proto, pc);
				if (line > 0)
					lines.push_back(line);
			}
			// The parser limits nesting (LUAI_MAXCCALLS); the bound keeps a corrupt prototype finite.
			if (depth >= 256)
				return;
			for (int i = 0; i < proto->sizep; i++)
				CollectProtoLines(proto->p[i], lines, depth + 1);
		}

	}

	void LuaInternals::ForEachThread(lua_State* L, const std::function<void(lua_State* thread)>& function)
	{
		global_State* g = G(L);
		function(g->mainthread);
		// Threads cannot have finalizers (only tables and userdata can), so every coroutine is on
		// 'allgc', in incremental and in generational mode alike.
		for (GCObject* object = g->allgc; object != nullptr; object = object->next)
		{
			if (object->tt == LUA_VTHREAD)
				function(gco2th(object));
		}
	}

	std::string_view LuaInternals::GetSource(const lua_Debug* debug)
	{
		const CallInfo* call = debug ? debug->i_ci : nullptr;
		if (!call || !isLua(call))
			return {};
		const TString* source = ci_func(call)->p->source;
		if (!source)
			return {};
		return std::string_view(getstr(source), tsslen(source));
	}

	bool LuaInternals::AreHooksAllowed(const lua_State* L)
	{
		return L->allowhook != 0;
	}

	void LuaInternals::SetHooksAllowed(lua_State* L, bool allowed)
	{
		L->allowhook = static_cast<lu_byte>(allowed ? 1 : 0);
	}

	Result<std::vector<int>> LuaInternals::CollectCodeLines(std::string_view source, std::string_view chunkName)
	{
		std::unique_ptr<lua_State, ScratchStateCloser> state(luaL_newstate());
		if (!state)
			return Error("could not create a Lua state (out of memory)");
		lua_State* L = state.get();
		source = WithoutByteOrderMark(source);
		const std::string name = "@" + std::string(chunkName);
		if (luaL_loadbufferx(L, source.data(), source.size(), name.c_str(), "t") != LUA_OK)
		{
			size_t length = 0;
			const char* message = lua_tolstring(L, -1, &length);
			return Error("{}", message ? std::string_view(message, length) : std::string_view("syntax error"));
		}
		const TValue* chunk = s2v(L->top.p - 1);
		if (!ttisLclosure(chunk))
			return Error("the chunk did not compile to a Lua function");
		std::vector<int> lines;
		CollectProtoLines(clLvalue(chunk)->p, lines, 0);
		std::sort(lines.begin(), lines.end());
		lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
		return lines;
	}

}
