#include <doctest/doctest.h>

#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Regression tests for re-entrancy and lifetime hazards: scripts that change the engine's state from
// inside the callbacks that report it.

TEST_SUITE("Scripting")
{
	TEST_CASE("Scripting: finalizers cannot be installed by scripts")
	{
		ScriptingFixture fixture;
		fixture.Start();
		CHECK(fixture.RunExpectingError("setmetatable({}, { __gc = function() while true do end end })").find("__gc metamethods are not allowed") != std::string::npos);
		// Other metatables still work; a __gc field added later is never called (Lua marks objects
		// for finalization only when the metatable is set).
		CHECK(fixture.Run("local mt = {} local t = setmetatable({}, mt) mt.__gc = function() error('x') end t = nil collectgarbage() return 'ok'") == "ok");
		CHECK(fixture.Run("return getmetatable(setmetatable({}, { __index = { x = 4 } })) ~= nil") == "true");
	}

	TEST_CASE("Scripting: OnDestroy that removes the Script component runs once")
	{
		ScriptingFixture fixture;
		const AssetHandle remover = fixture.AddScript("Remover", R"(
			local Remover = {}
			function Remover:OnDestroy()
				Debug.Log("remover destroyed")
				if self.entity:HasComponent("Script") then self.entity:RemoveComponent("Script") end
			end
			return Remover)");
		Entity entity = fixture.CreateEntityWithScripts("Remover", { remover });
		fixture.Step(1);
		ScriptLogCapture log;
		fixture.Run("Scene.FindEntityByName('Remover'):RemoveComponent('Script')");
		CHECK(log.Count("remover destroyed") == 1);
		CHECK_FALSE(entity.HasComponent<ScriptComponent>());
		CHECK(fixture.GetSystem().GetInstanceCount() == 0);
	}

	TEST_CASE("Scripting: scripts added during OnCreate keep the component order")
	{
		ScriptingFixture fixture;
		const AssetHandle adder = fixture.AddScript("Adder", R"(
			local Adder = {}
			function Adder:OnCreate()
				self.entity:AddScript("Assets/Scripts/Tag.lua", { name = "added" })
			end
			return Adder)");
		const AssetHandle tag = fixture.AddScript("Tag", "return { Properties = { name = 'tag' } }");
		Entity entity = fixture.GetScene().CreateEntity("Ordered");
		ScriptComponent component;
		component.Scripts.push_back(ScriptEntry{ adder, true, Value::Map() });
		ScriptEntry second{ tag, true, Value::Map() };
		second.Properties.Set("name", Value::String("second"));
		component.Scripts.push_back(std::move(second));
		entity.AddComponent<ScriptComponent>(std::move(component));
		fixture.Start();

		REQUIRE(entity.GetComponent<ScriptComponent>().Scripts.size() == 3);
		ScriptSystem& system = fixture.GetSystem();
		CHECK(system.GetInstanceProperty(entity, 1, "name") == Value::String("second"));
		CHECK(system.GetInstanceProperty(entity, 2, "name") == Value::String("added"));
	}

	TEST_CASE("Scripting: scripts added while an entity is destroyed are destroyed with it")
	{
		ScriptingFixture fixture;
		const AssetHandle phoenix = fixture.AddScript("Phoenix", R"(
			local Phoenix = {}
			function Phoenix:OnDestroy()
				if not self.reborn then
					self.entity:AddScript("Assets/Scripts/Ash.lua")
				end
			end
			return Phoenix)");
		fixture.AddScript("Ash", R"(
			local Ash = {}
			function Ash:OnDestroy() Debug.Log("ash destroyed") end
			return Ash)");
		fixture.CreateEntityWithScripts("Phoenix", { phoenix });
		fixture.Step(1);
		ScriptLogCapture log;
		fixture.Run("Scene.FindEntityByName('Phoenix'):Destroy()");
		fixture.Step(1);
		CHECK(log.Count("ash destroyed") == 1);
		CHECK(fixture.GetSystem().GetInstanceCount() == 0);
	}

	TEST_CASE("Scripting: coroutines closed with to-be-closed variables that touch coroutines")
	{
		ScriptingFixture fixture;
		const AssetHandle closer = fixture.AddScript("Closer", R"(
			local Closer = {}
			function Closer:OnStart()
				self.id = self:StartCoroutine(function()
					local guard <close> = setmetatable({}, { __close = function()
						Debug.Log("closing")
						self:StopCoroutine(self.id)
						self:StartCoroutine(function() coroutine.yield() end)
					end })
					while true do coroutine.yield() end
				end)
			end
			function Closer:Stop() self:StopAllCoroutines() end
			return Closer)");
		fixture.CreateEntityWithScripts("Closer", { closer });
		fixture.Step(2);
		ScriptLogCapture log;
		fixture.Run("Scene.FindEntityByName('Closer'):SendMessage('Stop')");
		CHECK(log.Count("closing") == 1);
		fixture.Step(2);
		fixture.GetScene().OnRuntimeStop();
		CHECK(LuaContext::GetPanicCount() == 0);
	}

	TEST_CASE("Scripting: an endless to-be-closed handler is stopped by the budget")
	{
		ScriptSettings settings = ScriptingFixture::DefaultSettings();
		settings.InstructionBudget = 1'000'000;
		ScriptingFixture fixture(settings);
		const AssetHandle stuck = fixture.AddScript("Stuck", R"(
			local Stuck = {}
			function Stuck:OnStart()
				self:StartCoroutine(function()
					local guard <close> = setmetatable({}, { __close = function() while true do end end })
					coroutine.yield()
				end)
			end
			return Stuck)");
		Entity entity = fixture.CreateEntityWithScripts("Stuck", { stuck });
		fixture.Step(1);
		ScriptLogCapture log;
		entity.GetComponent<EntityInfoComponent>().Active = false;
		fixture.Step(1);
		CHECK(log.Contains({ "closing a stopped coroutine failed", "instruction budget" }));
	}

	TEST_CASE("Scripting: a coroutine resumed by a script is not closed while it runs")
	{
		ScriptingFixture fixture;
		const AssetHandle hijack = fixture.AddScript("Hijack", R"(
			local Hijack = {}
			function Hijack:OnStart()
				self:StartCoroutine(function()
					self.thread = coroutine.running()
					coroutine.yield()
					self:StopAllCoroutines()
					self.after = true
				end)
				coroutine.resume(self.thread)
			end
			return Hijack)");
		fixture.CreateEntityWithScripts("Hijack", { hijack });
		fixture.Step(3);
		CHECK(fixture.Run("return tostring(Scene.FindEntityByName('Hijack'):GetScript('Hijack').after)") == "true");
		CHECK(LuaContext::GetPanicCount() == 0);
	}

	TEST_CASE("Scripting: StartCoroutine with many arguments")
	{
		ScriptingFixture fixture;
		const AssetHandle many = fixture.AddScript("Many", R"(
			local Many = {}
			function Many:Go()
				local values = {}
				for i = 1, 500 do values[i] = i end
				self:StartCoroutine(function(...) self.count = select("#", ...) end, table.unpack(values))
			end
			return Many)");
		fixture.CreateEntityWithScripts("Many", { many });
		fixture.Step(1);
		fixture.Run("Scene.FindEntityByName('Many'):SendMessage('Go')");
		CHECK(fixture.Run("return Scene.FindEntityByName('Many'):GetScript('Many').count") == "500");
	}

	TEST_CASE("Scripting: an Entity value never names a newer entity on a reused handle")
	{
		ScriptingFixture fixture;
		Scene& scene = fixture.GetScene();
		LuaContextSpecification specification;
		specification.Kind = LuaContextKind::Runtime;
		specification.TargetScene = &scene;
		specification.Settings = ScriptingFixture::DefaultSettings();
		Result<Scope<LuaContext>> created = LuaContext::Create(specification);
		REQUIRE(created.IsOk());
		LuaContext& context = **created;
		lua_State* L = context.GetState();

		// Edit mode destroys at once, and EnTT reuses the freed slot with a 12-bit version.
		Entity original = scene.CreateEntity("Original");
		const entt::entity handle = original.GetHandle();
		ScriptError error;
		int originalRef = LUA_NOREF;
		REQUIRE(context.ProtectedInvoke([&](lua_State* S) -> int {
			PushEntity(S, handle);
			originalRef = luaL_ref(S, LUA_REGISTRYINDEX);
			return 0;
		}, error));
		scene.DestroyEntity(original);
		Entity reused;
		for (int i = 0; i < 10000 && !reused; i++)
		{
			Entity candidate = scene.CreateEntity("Candidate");
			if (candidate.GetHandle() == handle)
				reused = candidate;
			else
				scene.DestroyEntity(candidate);
		}
		REQUIRE(reused);

		lua_rawgeti(L, LUA_REGISTRYINDEX, originalRef);
		const ScriptEntity* stale = ToScriptEntity(L, -1);
		REQUIRE(stale);
		CHECK_FALSE(IsLive(scene, *stale));
		bool distinct = false;
		REQUIRE(context.ProtectedInvoke([&](lua_State* S) -> int {
			PushEntity(S, reused.GetHandle());
			distinct = !lua_rawequal(S, -1, -2);
			const ScriptEntity* fresh = ToScriptEntity(S, -1);
			distinct = distinct && fresh && fresh->ID == reused.GetUUID();
			lua_pop(S, 1);
			return 0;
		}, error, 0, 0, 1));
		CHECK(distinct);
		luaL_unref(L, LUA_REGISTRYINDEX, originalRef);
	}
}
