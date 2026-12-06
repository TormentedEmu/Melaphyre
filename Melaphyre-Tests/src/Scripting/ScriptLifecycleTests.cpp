#include <doctest/doctest.h>

#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// Records every callback into the shared Events table as "<label>:<callback>".
	constexpr const char* RecorderSource = R"(
		local Events = require("Scripts.Events")
		local Recorder = { Properties = { label = "R" } }
		for _, name in ipairs({ "OnCreate", "OnEnable", "OnStart", "OnFixedUpdate", "OnUpdate", "OnLateUpdate", "OnDisable", "OnDestroy" }) do
			Recorder[name] = function(self) Events[#Events + 1] = self.label .. ":" .. name end
		end
		return Recorder)";

	constexpr const char* EventsSource = "return {}";

	std::string Events(ScriptingFixture& fixture)
	{
		return fixture.Run("return table.concat(require('Scripts.Events'), ' ')");
	}

	void ClearEvents(ScriptingFixture& fixture)
	{
		fixture.Run("local events = require('Scripts.Events') for i = #events, 1, -1 do events[i] = nil end");
	}

	Entity AddRecorder(ScriptingFixture& fixture, AssetHandle recorder, const std::string& name, const std::string& label, Entity parent = {})
	{
		Entity entity = parent ? fixture.GetScene().CreateEntity(name, parent) : fixture.GetScene().CreateEntity(name);
		ScriptComponent component;
		ScriptEntry entry{ recorder, true, Value::Map() };
		entry.Properties.Set("label", Value::String(label));
		component.Scripts.push_back(std::move(entry));
		entity.AddComponent<ScriptComponent>(std::move(component));
		return entity;
	}

	// Temporarily adds a method to a registered component (methods are normally added by the
	// module that implements them, at registration).
	class ScopedComponentMethod
	{
	public:
		ScopedComponentMethod(std::string_view component, MethodInfo method)
			: m_Component(const_cast<ComponentInfo*>(ComponentRegistry::Find(component)))
		{
			REQUIRE(m_Component);
			m_Component->Methods.push_back(std::move(method));
		}

		~ScopedComponentMethod()
		{
			m_Component->Methods.pop_back();
		}

		ScopedComponentMethod(const ScopedComponentMethod&) = delete;
		ScopedComponentMethod& operator=(const ScopedComponentMethod&) = delete;
	private:
		ComponentInfo* m_Component;
	};

	Result<Value> ScaleIntensity(Scene& scene, entt::entity entity, std::span<const Value> arguments)
	{
		LightComponent& light = scene.GetRegistry().get<LightComponent>(entity);
		Result<double> factor = arguments[0].ToFloat();
		if (factor.IsError())
			return Error("Factor: {}", factor.GetError());
		light.Intensity *= static_cast<float>(*factor);
		return Value::Float(light.Intensity);
	}

	double TestExtensionValue()
	{
		return 42.0;
	}

	void RegisterTestExtension(LuaApiBinder& binder)
	{
		binder.Namespace("TestExtension", "A binding module added by a test.").Function("Value", "(): number", "Returns 42.", &TestExtensionValue);
	}

}

TEST_SUITE("Scripting")
{
	TEST_CASE("Scripting: lifecycle callbacks run in creation order and stop in reverse")
	{
		ScriptingFixture fixture;
		fixture.AddScriptAt("Assets/Scripts/Events.lua", EventsSource);
		const AssetHandle recorder = fixture.AddScript("Recorder", RecorderSource);
		Entity parent = AddRecorder(fixture, recorder, "Parent", "P");
		AddRecorder(fixture, recorder, "Child", "C", parent);
		AddRecorder(fixture, recorder, "Second", "S");
		Entity inactive = AddRecorder(fixture, recorder, "Inactive", "I");
		inactive.GetComponent<EntityInfoComponent>().Active = false;

		fixture.Start();
		CHECK(Events(fixture) == "P:OnCreate P:OnEnable C:OnCreate C:OnEnable S:OnCreate S:OnEnable");
		ClearEvents(fixture);
		fixture.Step(1);
		CHECK(Events(fixture) == "P:OnStart C:OnStart S:OnStart P:OnFixedUpdate C:OnFixedUpdate S:OnFixedUpdate P:OnUpdate C:OnUpdate S:OnUpdate P:OnLateUpdate C:OnLateUpdate S:OnLateUpdate");

		// Activation from C++ (the editor) is seen at the start of the next frame.
		ClearEvents(fixture);
		inactive.GetComponent<EntityInfoComponent>().Active = true;
		fixture.Step(1);
		CHECK(Events(fixture).starts_with("I:OnCreate I:OnEnable I:OnStart P:OnFixedUpdate"));

		ClearEvents(fixture);
		fixture.GetScene().OnRuntimeStop();
		// The context is gone: read the events through a fresh check of the log instead.
		CHECK(fixture.GetScene().GetSystem<ScriptSystem>() == nullptr);
	}

	TEST_CASE("Scripting: runtime stop calls OnDisable and OnDestroy in reverse creation order")
	{
		ScriptingFixture fixture;
		const AssetHandle logger = fixture.AddScript("Logger", R"(
			local Logger = { Properties = { label = "L" } }
			function Logger:OnDisable() Debug.Log("stop-order " .. self.label .. ":OnDisable") end
			function Logger:OnDestroy() Debug.Log("stop-order " .. self.label .. ":OnDestroy") end
			return Logger)");
		for (const char* label : { "A", "B" })
		{
			Entity entity = fixture.CreateEntityWithScripts(label, { logger });
			entity.GetComponent<ScriptComponent>().Scripts[0].Properties.Set("label", Value::String(label));
		}
		fixture.Step(1);
		ScriptLogCapture log;
		fixture.GetScene().OnRuntimeStop();
		std::vector<std::string> order;
		for (const std::string& message : log.GetMessages())
		{
			if (const size_t position = message.find("stop-order "); position != std::string::npos)
				order.push_back(message.substr(position + 11));
		}
		CHECK(order == std::vector<std::string>{ "B:OnDisable", "B:OnDestroy", "A:OnDisable", "A:OnDestroy" });
	}

	TEST_CASE("Scripting: instances created during a frame join the next frame")
	{
		ScriptingFixture fixture;
		fixture.AddScriptAt("Assets/Scripts/Events.lua", EventsSource);
		const AssetHandle recorder = fixture.AddScript("Recorder", RecorderSource);
		fixture.AddScript("Spawner", R"(
			local Spawner = {}
			function Spawner:OnUpdate()
				if not self.spawned then
					self.spawned = true
					Scene.CreateEntity("Spawned"):AddScript("Assets/Scripts/Recorder.lua", { label = "N" })
				end
			end
			return Spawner)");
		fixture.CreateEntityWithScripts("Spawner", { fixture.GetAssets().FindScript("Assets/Scripts/Spawner.lua").value() });
		(void)recorder;
		fixture.Step(1);
		// Created during OnUpdate: OnCreate/OnEnable at once, no OnUpdate or OnLateUpdate this frame.
		CHECK(Events(fixture) == "N:OnCreate N:OnEnable");
		fixture.Step(1);
		CHECK(Events(fixture) == "N:OnCreate N:OnEnable N:OnStart N:OnFixedUpdate N:OnUpdate N:OnLateUpdate");
	}

	TEST_CASE("Scripting: a destroyed entity stops receiving callbacks at once")
	{
		ScriptingFixture fixture;
		fixture.AddScriptAt("Assets/Scripts/Events.lua", EventsSource);
		const AssetHandle recorder = fixture.AddScript("Recorder", RecorderSource);
		const AssetHandle killer = fixture.AddScript("Killer", R"(
			local Killer = {}
			function Killer:OnUpdate()
				self.frames = (self.frames or 0) + 1
				if self.frames == 2 then Scene.FindEntityByName("Victim"):Destroy() end
			end
			return Killer)");
		fixture.CreateEntityWithScripts("Killer", { killer });
		AddRecorder(fixture, recorder, "Victim", "V");
		fixture.Step(1);
		ClearEvents(fixture);
		fixture.Step(1);
		// Destroyed in the Killer's OnUpdate, which runs first: no OnUpdate/OnLateUpdate afterwards.
		CHECK(Events(fixture) == "V:OnFixedUpdate V:OnDisable V:OnDestroy");
		CHECK(fixture.GetSystem().GetInstanceCount() == 1);
	}

	TEST_CASE("Scripting: errors and endless loops stop only the failing instance")
	{
		ScriptSettings settings = ScriptingFixture::DefaultSettings();
		settings.InstructionBudget = 1'000'000;
		ScriptingFixture fixture(settings);
		const AssetHandle looper = fixture.AddScript("Looper", R"(
			local Looper = {}
			function Looper:OnUpdate() while true do end end
			return Looper)");
		const AssetHandle counter = fixture.AddScript("Counter", R"(
			local Counter = {}
			function Counter:OnUpdate() self.count = (self.count or 0) + 1 end
			return Counter)");
		const AssetHandle broken = fixture.AddScript("Broken", "return {");
		Entity entity = fixture.CreateEntityWithScripts("Mixed", { looper, broken, counter });
		fixture.CreateEntityWithScripts("Mixed2", { broken });
		ScriptLogCapture log;
		fixture.Step(3);
		CHECK(fixture.Run("return Scene.FindEntityByName('Mixed'):GetScript('Counter').count") == "3");
		const ScriptError* fault = fixture.GetSystem().GetInstanceFault(entity, 0);
		REQUIRE(fault);
		CHECK(fault->Message.find("instruction budget") != std::string::npos);
		CHECK(fault->Context == fmt::format("Looper:OnUpdate on entity 'Mixed' ({})", entity.GetUUID()));
		CHECK(fault->File == "Assets/Scripts/Looper.lua");
		CHECK(fault->Line == 3);
		// The fault is logged once with file:line; the broken class once for both entities.
		CHECK(log.Count("Looper:OnUpdate on entity 'Mixed'") == 1);
		CHECK(log.Count("Script 'Assets/Scripts/Broken.lua' failed to load") == 1);
		CHECK(LuaContext::GetPanicCount() == 0);
	}

	TEST_CASE("Scripting: deep SendMessage recursion ends in a Lua error, not a crash")
	{
		ScriptingFixture fixture;
		const AssetHandle echo = fixture.AddScript("Echo", R"(
			local Echo = {}
			function Echo:Bounce(depth)
				self.depth = depth
				self.entity:SendMessage("Bounce", depth + 1)
			end
			return Echo)");
		Entity entity = fixture.CreateEntityWithScripts("Echo", { echo });
		fixture.Start();
		ScriptLogCapture log;
		fixture.Run("Scene.FindEntityByName('Echo'):SendMessage('Bounce', 1)");
		CHECK(log.Contains({ "stack overflow" }));
		CHECK(fixture.GetSystem().GetInstanceFault(entity, 0) != nullptr);
		// Lua's C-call limit, not the native stack, ends the recursion.
		const int depth = std::stoi(fixture.Run("return Scene.FindEntityByName('Echo'):GetScript('Echo').depth"));
		CHECK(depth > 30);
		CHECK(depth < 200);
	}

	TEST_CASE("Scripting: coroutines resume after OnUpdate with deterministic time")
	{
		ScriptingFixture fixture;
		const AssetHandle timer = fixture.AddScript("Timer", R"(
			local Timer = {}
			function Timer:OnStart()
				self.log = {}
				self:StartCoroutine(function()
					while true do
						Coroutine.WaitForSeconds(0.1)
						self.log[#self.log + 1] = Time.frameCount
					end
				end)
			end
			return Timer)");
		Entity entity = fixture.CreateEntityWithScripts("Timer", { timer });
		fixture.Step(20);
		CHECK(fixture.Run("return table.concat(Scene.FindEntityByName('Timer'):GetScript('Timer').log, ',')") == "7,13,19");
		// Time scale 0 freezes WaitForSeconds.
		fixture.GetScene().SetTimeScale(0.0f);
		fixture.Step(30);
		CHECK(fixture.Run("return #Scene.FindEntityByName('Timer'):GetScript('Timer').log") == "3");
		// Pausing the scene resumes nothing.
		fixture.GetScene().SetTimeScale(1.0f);
		fixture.GetScene().SetPaused(true);
		fixture.Step(30);
		CHECK(fixture.Run("return #Scene.FindEntityByName('Timer'):GetScript('Timer').log") == "3");
		(void)entity;
	}

	TEST_CASE("Scripting: component methods registered through reflection are callable from Lua")
	{
		MethodInfo method;
		method.Name = "ScaleIntensity";
		method.Description = "Multiplies the intensity.";
		method.Parameters = { { "Factor", ValueType::Float } };
		method.ReturnType = ValueType::Float;
		method.Invoke = &ScaleIntensity;
		ScopedComponentMethod scoped("Light", method);

		ScriptingFixture fixture;
		fixture.Start();
		CHECK(fixture.Run("local light = Scene.CreateEntity('Lamp'):AddComponent('Light') light.intensity = 2 return light:ScaleIntensity(3)") == "6.0");
		CHECK(fixture.RunExpectingError("Scene.FindEntityByName('Lamp'):GetComponent('Light'):ScaleIntensity('x')").find("Light:ScaleIntensity argument 1 (Factor): expected number") != std::string::npos);
		CHECK(fixture.RunExpectingError("Scene.FindEntityByName('Lamp'):GetComponent('Light'):ScaleIntensity(1, 2)").find("takes 1 argument(s), got 2") != std::string::npos);
		CHECK(fixture.RunExpectingError("local light = Scene.FindEntityByName('Lamp'):GetComponent('Light') light.ScaleIntensity(2)").find("call methods with ':'") != std::string::npos);
		const LuaApiMember* member = fixture.GetSystem().GetLuaContext()->GetApiRegistry().FindMember("Light", "ScaleIntensity");
		REQUIRE(member);
		CHECK(member->Signatures.front().Parameters.front().Type == "number");
		// A parameter of no particular type (a message's data) takes any value, not nil.
		const LuaApiMember* send = fixture.GetSystem().GetLuaContext()->GetApiRegistry().FindMember("NetworkIdentity", "SendToServer");
		REQUIRE(send);
		REQUIRE(send->Signatures.front().Parameters.size() == 3);
		CHECK(send->Signatures.front().Parameters[1].Type == "any");
	}

	TEST_CASE("Scripting: binding modules extend every new Lua state")
	{
		ScriptEngine::AddBindingModule({ "TestExtension", &RegisterTestExtension });
		{
			ScriptingFixture fixture;
			fixture.Start();
			CHECK(fixture.Run("return TestExtension.Value()") == "42.0");
		}
		ScriptEngine::RemoveBindingModule("TestExtension");
		ScriptingFixture fixture;
		fixture.Start();
		CHECK(fixture.RunExpectingError("return TestExtension.Value()").find("TestExtension") != std::string::npos);
	}

	TEST_CASE("Scripting: a scene without a script provider reports and keeps running")
	{
		ScriptingFixture fixture;
		ScriptEngine::SetAssetProvider(nullptr);
		Scene scene("NoProvider");
		Entity entity = scene.CreateEntity("Scripted");
		entity.AddComponent<ScriptComponent>().Scripts.push_back(ScriptEntry{ 12345, true, Value::Map() });
		ScriptLogCapture log;
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(1.0f / 60.0f);
		scene.OnRuntimeStop();
		CHECK(log.Contains({ "no script asset provider is set" }));
		ScriptEngine::SetAssetProvider(fixture.GetAssetsRef());
	}

	TEST_CASE("Scripting: scenes without scripts create no Lua state")
	{
		ScriptingFixture fixture;
		fixture.GetScene().CreateEntity("Plain");
		ScriptLogCapture log;
		fixture.Step(2);
		CHECK_FALSE(log.Contains({ "Lua random seed" }));
	}
}
