#include <doctest/doctest.h>

#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaSandbox.h"

#include <set>
#include <stdexcept>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// The configuration the error handling depends on (Docs/Design/Scripting.md §2.3, §25).
static_assert(LUA_VERSION_NUM == 504);
static_assert(SOL_IS_ON(SOL_USING_CXX_LUA));
static_assert(SOL_IS_OFF(SOL_PROPAGATE_EXCEPTIONS));
static_assert(SOL_IS_OFF(SOL_EXCEPTIONS_CATCH_ALL));

namespace {

	Scope<LuaContext> CreateDefinitionsContext(ScriptSettings settings = ScriptingFixture::DefaultSettings(), std::vector<ScriptBindingModule> modules = {})
	{
		LuaContextSpecification specification;
		specification.Kind = LuaContextKind::Definitions;
		specification.Name = "test";
		specification.Settings = settings;
		specification.BindingModules = std::move(modules);
		Result<Scope<LuaContext>> context = LuaContext::Create(specification);
		REQUIRE_MESSAGE(context.IsOk(), (context.IsOk() ? std::string() : context.GetError()));
		return std::move(context).GetValue();
	}

	std::string Execute(LuaContext& context, std::string_view code)
	{
		Result<std::vector<std::string>> results = context.Execute(code, "Assets/Scripts/Test.lua");
		INFO("Lua: " << code);
		REQUIRE_MESSAGE(results.IsOk(), (results.IsOk() ? std::string() : results.GetError()));
		return results->empty() ? std::string() : results->front();
	}

	std::string ExecuteError(LuaContext& context, std::string_view code)
	{
		Result<std::vector<std::string>> results = context.Execute(code, "Assets/Scripts/Test.lua");
		INFO("Lua: " << code);
		REQUIRE_MESSAGE(results.IsError(), "expected an error");
		return results.GetError();
	}

	double Throws(double)
	{
		throw std::runtime_error("boom from C++");
	}

	void RegisterThrowingBinding(LuaApiBinder& binder)
	{
		binder.Namespace("TestNative", "Test bindings.").Function("Throws", "(value: number): number", "Throws a C++ exception.", &Throws);
	}

	// Calls the global function `name` in a protected call and fills `error` on failure.
	bool CallScript(LuaContext& context, std::string_view code, ScriptError& error)
	{
		return context.ProtectedInvoke([&](lua_State* L) -> int {
			context.LoadChunk(L, code, "Assets/Scripts/Errors/A/Very/Long/Path/That/Is/Longer/Than/Sixty/Characters/Script.lua");
			lua_call(L, 0, 0);
			return 0;
		}, error);
	}

}

TEST_SUITE("Scripting")
{
	TEST_CASE("Scripting: a C++ exception in a binding becomes a Lua error with its message")
	{
		ScriptBindingModule module{ "TestNative", &RegisterThrowingBinding };
		Scope<LuaContext> context = CreateDefinitionsContext(ScriptingFixture::DefaultSettings(), { module });
		CHECK(Execute(*context, "local ok, message = pcall(TestNative.Throws, 1) return tostring(ok) .. ' ' .. message") == "false boom from C++");
		const std::string error = ExecuteError(*context, "TestNative.Throws(1)");
		CHECK(error.find("boom from C++") != std::string::npos);
	}

	TEST_CASE("Scripting: contexts are created and closed with a balanced allocator")
	{
		const uint32_t panics = LuaContext::GetPanicCount();
		Scope<LuaContext> first = CreateDefinitionsContext();
		Scope<LuaContext> second = CreateDefinitionsContext();
		CHECK(first->GetAllocator().GetUsed() > 0);
		CHECK(Execute(*first, "return 1 + 2") == "3");
		CHECK(Execute(*second, "return Vec3(1, 2, 3).y") == "2.0");
		first.reset();
		CHECK(Execute(*second, "return 'still alive'") == "still alive");
		second.reset();
		CHECK(LuaContext::GetPanicCount() == panics);
	}

	TEST_CASE("Scripting: the sandbox holds exactly the whitelisted standard names and the engine API")
	{
		Scope<LuaContext> context = CreateDefinitionsContext();
		lua_State* L = context->GetState();
		std::set<std::string> names;
		context->PushSandbox();
		lua_pushnil(L);
		while (lua_next(L, -2))
		{
			lua_pop(L, 1);
			names.insert(std::string(LuaStringView(L, -1)));
		}
		lua_pop(L, 1);

		std::set<std::string> expected;
		for (const LuaApiType& type : context->GetApiRegistry().GetTypes())
		{
			if (type.Kind == LuaApiTypeKind::Namespace || type.Kind == LuaApiTypeKind::Enum)
				expected.insert(type.Name);
			else if (type.Kind == LuaApiTypeKind::Class && type.Name != "Behaviour" && type.Name != "Collision")
				expected.insert(type.Name);
		}
		for (const LuaApiMember& member : context->GetApiRegistry().GetMembers())
		{
			if (member.Owner == "_G")
				expected.insert(member.Name);
		}
		for (const char* standard : { "assert", "error", "getmetatable", "ipairs", "next", "pairs", "pcall", "rawequal", "rawget", "rawlen", "rawset", "select", "setmetatable", "tonumber", "tostring", "type", "xpcall", "warn", "_VERSION", "coroutine", "string", "table", "math", "utf8", "os", "load", "collectgarbage" })
			expected.insert(standard);
		CHECK(names == expected);
		for (const std::string& name : names)
		{
			const bool known = LuaSandbox::IsStandardName(name) || context->GetApiRegistry().FindType(name) || context->GetApiRegistry().FindMember("_G", name);
			CHECK_MESSAGE(known, name);
		}
	}

	TEST_CASE("Scripting: sandbox escapes are blocked")
	{
		Scope<LuaContext> context = CreateDefinitionsContext();
		CHECK(Execute(*context, "return tostring(io) .. tostring(debug) .. tostring(package) .. tostring(dofile) .. tostring(loadfile)") == "nilnilnilnilnil");
		CHECK(Execute(*context, "return tostring(string.dump) .. tostring(os.execute) .. tostring(os.exit) .. tostring(os.getenv) .. tostring(os.remove)") == "nilnilnilnilnil");
		CHECK(Execute(*context, "return type(os.time()) .. type(os.clock()) .. type(os.date('%Y'))") == "numbernumberstring");
		CHECK(ExecuteError(*context, "return os.date('%z')").find("invalid conversion specifier") != std::string::npos);
		// Binary chunks, explicitly or by content.
		CHECK(ExecuteError(*context, "return load('return 1', 'x', 'b')").find("binary chunks are not allowed") != std::string::npos);
		CHECK(Execute(*context, "local f, message = load('\\27Lua') return message").find("binary chunk") != std::string::npos);
		// load without an env runs in a fresh environment, never the real globals.
		CHECK(Execute(*context, "secret = 1 local f = load('return secret') return tostring(f())") == "nil");
		CHECK(Execute(*context, "local f = load('return Vec3 ~= nil and print ~= nil') return tostring(f())") == "true");
		CHECK(Execute(*context, "local f = load('return x', 'chunk', 't', { x = 5 }) return f()") == "5");
		// Environments and engine types are locked.
		CHECK(Execute(*context, "return tostring(getmetatable(_ENV))") == "false");
		CHECK(ExecuteError(*context, "setmetatable(_ENV, {})").find("protected metatable") != std::string::npos);
		CHECK(Execute(*context, "return getmetatable(Vec3(1, 2, 3))") == "Vec3");
		CHECK(ExecuteError(*context, "setmetatable(Vec3(1, 2, 3), {})").find("") != std::string::npos);
		CHECK(Execute(*context, "return getmetatable('')") == "string");
		CHECK(ExecuteError(*context, "Vec3.MyHelper = function() end").find("engine types are read-only") != std::string::npos);
		CHECK(ExecuteError(*context, "Vec3.zero = 5").find("engine types are read-only") != std::string::npos);
		CHECK(ExecuteError(*context, "Mathf.foo = 1").find("engine namespaces are read-only") != std::string::npos);
		CHECK(ExecuteError(*context, "Mathf.pi = 3").find("read-only") != std::string::npos);
		CHECK(ExecuteError(*context, "rawset(Mathf, 'pi', 3)").find("table expected") != std::string::npos);
		CHECK(ExecuteError(*context, "Key.Space = 1").find("read-only") != std::string::npos);
		CHECK(ExecuteError(*context, "return Mathf.Lerpp").find("did you mean 'Lerp'") != std::string::npos);
		// require cannot reach the real globals or loaded libraries.
		CHECK(ExecuteError(*context, "return require('_G')").find("not found") != std::string::npos);
		CHECK(ExecuteError(*context, "return require('../secret')").find("invalid module name") != std::string::npos);
		// The garbage collector cannot be stopped.
		CHECK(ExecuteError(*context, "collectgarbage('stop')").find("not allowed") != std::string::npos);
		CHECK(Execute(*context, "return type(collectgarbage('count'))") == "number");
		// Replacing names only affects the script's own environment.
		CHECK(Execute(*context, "Vec3 = false _G.print = false return tostring(Vec3) .. tostring(print)") == "falsefalse");
		CHECK(Execute(*context, "return Vec3(1, 2, 3).z") == "3.0");
	}

	TEST_CASE("Scripting: pairs order and math.random are reproducible")
	{
		const char* code = "local t = { speed = 1, jumpImpulse = 2, target = 3, tint = 4, alpha = 5 } local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
						   "return table.concat(keys, ',') .. ':' .. math.random(1, 1000000) .. ',' .. math.random(1, 1000000)";
		Scope<LuaContext> first = CreateDefinitionsContext();
		Scope<LuaContext> second = CreateDefinitionsContext();
		CHECK(Execute(*first, code) == Execute(*second, code));
		ScriptSettings seeded = ScriptingFixture::DefaultSettings();
		seeded.RandomSeed = 1234;
		Scope<LuaContext> third = CreateDefinitionsContext(seeded);
		CHECK(third->GetRandomSeed() == 1234);
		CHECK(Execute(*third, code) != Execute(*first, code));
	}

	TEST_CASE("Scripting: errors carry the full file path, the line and a traceback")
	{
		Scope<LuaContext> context = CreateDefinitionsContext();
		ScriptError error;
		REQUIRE_FALSE(CallScript(*context, "local t = nil\nlocal function f()\n  return t.x\nend\nf()", error));
		CHECK(error.File == "Assets/Scripts/Errors/A/Very/Long/Path/That/Is/Longer/Than/Sixty/Characters/Script.lua");
		CHECK(error.Line == 3);
		CHECK(error.Message.find("attempt to index a nil value") != std::string::npos);
		CHECK(error.Traceback.find("Assets/Scripts/Errors/A/Very/Long/Path/That/Is/Longer/Than/Sixty/Characters/Script.lua:5") != std::string::npos);

		// error(msg, 2) points at the caller.
		REQUIRE_FALSE(CallScript(*context, "local function check(v)\n  if not v then error('value expected', 2) end\nend\n\ncheck(false)", error));
		CHECK(error.Line == 5);
		CHECK(error.Message == "value expected");

		// Non-string error objects.
		REQUIRE_FALSE(CallScript(*context, "error({ code = 1 })", error));
		CHECK(error.Message.find("error object is a table value") != std::string::npos);
		REQUIRE_FALSE(CallScript(*context, "error(setmetatable({}, { __tostring = function() return 'custom message' end }))", error));
		CHECK(error.Message == "custom message");
		// A failing __tostring on the error object.
		REQUIRE_FALSE(CallScript(*context, "error(setmetatable({}, { __tostring = function() error('nested') end }))", error));
		CHECK_FALSE(error.Message.empty());

		// Errors raised by bindings name Lua types, not C++ ones.
		REQUIRE_FALSE(CallScript(*context, "return Vec3.Dot(Vec3(1), 5)", error));
		CHECK(error.Message.find("glm::") == std::string::npos);
		CHECK(error.Line == 1);
	}

	TEST_CASE("Scripting: syntax errors report the line")
	{
		Scope<LuaContext> context = CreateDefinitionsContext();
		ScriptError error;
		REQUIRE_FALSE(CallScript(*context, "local x = 1\nlocal y = = 2", error));
		CHECK(error.Line == 2);
		CHECK(error.Message.find("unexpected symbol") != std::string::npos);
	}

	TEST_CASE("Scripting: the instruction budget stops endless loops, also inside pcall")
	{
		ScriptSettings settings = ScriptingFixture::DefaultSettings();
		settings.InstructionBudget = 2'000'000;
		Scope<LuaContext> context = CreateDefinitionsContext(settings);
		ScriptError error;
		REQUIRE_FALSE(CallScript(*context, "while true do end", error));
		CHECK(error.Message.find("instruction budget") != std::string::npos);
		REQUIRE_FALSE(CallScript(*context, "while true do pcall(function() while true do end end) end", error));
		CHECK(error.Message.find("instruction budget") != std::string::npos);
		// The budget is re-armed for the next call.
		CHECK(Execute(*context, "local n = 0 for i = 1, 100000 do n = n + i end return n") == "5000050000");
		// Coroutines created by scripts are bounded too.
		REQUIRE_FALSE(CallScript(*context, "local co = coroutine.wrap(function() while true do end end) co()", error));
		CHECK(error.Message.find("instruction budget") != std::string::npos);
		CHECK(Execute(*context, "local co = coroutine.wrap(function() for i = 1, 10 do coroutine.yield(i) end end) local s = 0 for i = 1, 10 do s = s + co() end return s") == "55");
	}

	TEST_CASE("Scripting: an unlimited budget runs long loops")
	{
		ScriptSettings settings = ScriptingFixture::DefaultSettings();
		settings.InstructionBudget = 0;
		Scope<LuaContext> context = CreateDefinitionsContext(settings);
		CHECK(Execute(*context, "local n = 0 for i = 1, 3000000 do n = n + 1 end return n") == "3000000");
	}

	TEST_CASE("Scripting: the memory cap turns huge allocations into script errors")
	{
		ScriptSettings settings = ScriptingFixture::DefaultSettings();
		settings.MemoryLimit = 8ull * 1024 * 1024;
		Scope<LuaContext> context = CreateDefinitionsContext(settings);
		CHECK(Execute(*context, "local ok, message = pcall(string.rep, 'x', 64 * 1024 * 1024) return tostring(ok) .. ' ' .. message") == "false not enough memory");
		const std::string error = ExecuteError(*context, "local t = {} for i = 1, 1e9 do t[i] = tostring(i) end");
		CHECK(error.find("not enough memory") != std::string::npos);
		// The state stays usable.
		CHECK(Execute(*context, "collectgarbage() return 'ok'") == "ok");
		CHECK(context->GetAllocator().GetPeak() <= settings.MemoryLimit);
	}

	TEST_CASE("Scripting: warn reaches the log")
	{
		ScriptLogCapture log;
		Scope<LuaContext> context = CreateDefinitionsContext();
		Execute(*context, "warn('@on') warn('watch ', 'out')");
		CHECK(log.Contains({ "Lua warning", "watch out" }));
		CHECK_FALSE(log.Contains({ "@on" }));
	}

	TEST_CASE("Scripting: scene functions are unavailable without a running scene")
	{
		Scope<LuaContext> context = CreateDefinitionsContext();
		const std::string createError = ExecuteError(*context, "Scene.CreateEntity('x')");
		INFO(createError);
		CHECK(createError.find("requires a running scene") != std::string::npos);
		CHECK(ExecuteError(*context, "return Time.deltaTime").find("requires a running scene") != std::string::npos);
		CHECK(Execute(*context, "local T = Time return tostring(T)") == "Time");
	}
}
