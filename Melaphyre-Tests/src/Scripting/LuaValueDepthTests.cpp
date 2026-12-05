#include <doctest/doctest.h>

#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"

// Regression tests: converting deeply nested values between Lua and the engine must report an
// error instead of overflowing the Lua stack (Lua guarantees only LUA_MINSTACK free slots).

using namespace Melaphyre;

namespace {

	// Leaves a table nested `levels` deep on top of the stack: { child = { child = ... } }.
	void PushNestedTable(lua_State* L, int levels)
	{
		lua_newtable(L);
		for (int level = 1; level < levels; level++)
		{
			lua_newtable(L);
			lua_pushvalue(L, -2);
			lua_setfield(L, -2, "child");
			lua_remove(L, -2);
		}
	}

	Value MakeNestedValue(int levels)
	{
		Value value = Value::Map();
		for (int level = 1; level < levels; level++)
		{
			Value outer = Value::Map();
			outer.Set("child", std::move(value));
			value = std::move(outer);
		}
		return value;
	}

	const Value* s_ValueToPush = nullptr;

	int PushTestValue(lua_State* L)
	{
		LuaValue::Push(L, *s_ValueToPush);
		return 1;
	}

}

TEST_SUITE("Scripting")
{
	TEST_CASE("Scripting: nested Lua tables convert within the limit and fail beyond it")
	{
		lua_State* L = luaL_newstate();
		REQUIRE(L);

		// Deeper than Lua's guaranteed stack slots, but within the conversion limit.
		PushNestedTable(L, 50);
		Result<Value> within = LuaValue::ToValue(L, -1);
		CHECK_MESSAGE(within.IsOk(), (within.IsOk() ? "" : within.GetError()));
		lua_settop(L, 0);

		PushNestedTable(L, 500);
		Result<Value> beyond = LuaValue::ToValue(L, -1);
		CHECK(beyond.IsError());
		lua_settop(L, 0);

		lua_close(L);
	}

	TEST_CASE("Scripting: pushing deeply nested values raises a Lua error, not a crash")
	{
		lua_State* L = luaL_newstate();
		REQUIRE(L);

		const Value within = MakeNestedValue(50);
		s_ValueToPush = &within;
		lua_pushcfunction(L, &PushTestValue);
		CHECK(lua_pcall(L, 0, 1, 0) == LUA_OK);
		lua_settop(L, 0);

		const Value beyond = MakeNestedValue(200);
		s_ValueToPush = &beyond;
		lua_pushcfunction(L, &PushTestValue);
		CHECK(lua_pcall(L, 0, 1, 0) != LUA_OK);
		lua_settop(L, 0);

		s_ValueToPush = nullptr;
		lua_close(L);
	}
}
