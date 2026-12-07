#include <doctest/doctest.h>

#include "Debug/ProfilerTestUtils.h"
#include "Scripting/LuaDebuggerTestUtils.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Debug/ProfileAnalysis.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"

#include <optional>
#include <set>
#include <string>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Script time in the profiler (Docs/Design/Profiler.md §4): every behaviour callback, coroutine and message is
// timed as "<Class>.<Callback>" on its entity, so a slow script shows up under its own asset and entity. The
// scripts here move the profiler's clock themselves (TestClock.Advance), so their times are exact.

namespace {

	void AdvanceClock(double milliseconds)
	{
		ProfilerTestFixture::AdvanceNanoseconds(static_cast<int64_t>(milliseconds * 1.0e6));
	}

	void RegisterTestClock(LuaApiBinder& binder)
	{
		binder.Namespace("TestClock", "Moves the profiler's test clock (profiler tests only).").Function("Advance", "(milliseconds: number)", "Moves the clock on.", &AdvanceClock);
	}

	// The test clock as a Lua module for the duration of a test.
	struct ScopedTestClock
	{
		ScopedTestClock() { ScriptEngine::AddBindingModule({ "TestClock", &RegisterTestClock }); }
		~ScopedTestClock() { ScriptEngine::RemoveBindingModule("TestClock"); }

		ScopedTestClock(const ScopedTestClock&) = delete;
		ScopedTestClock& operator=(const ScopedTestClock&) = delete;
	};

	constexpr const char* SlowSource = R"lua(
		local Slow = {}
		function Slow:OnUpdate(dt) TestClock.Advance(5) end
		function Slow:OnFixedUpdate(dt) TestClock.Advance(0.5) end
		return Slow)lua";

	constexpr const char* FastSource = R"lua(
		local Fast = {}
		function Fast:OnStart()
			self:StartCoroutine(function()
				while true do
					TestClock.Advance(2)
					Coroutine.WaitForFrames(1)
				end
			end)
		end
		function Fast:OnUpdate(dt) TestClock.Advance(1) end
		function Fast:Ping() TestClock.Advance(3) end
		return Fast)lua";

	// Sends Ping to its own entity every frame: messages are timed as the receiver's.
	constexpr const char* PingerSource = R"lua(
		local Pinger = {}
		function Pinger:OnLateUpdate(dt) self.entity:SendMessage("Ping") end
		return Pinger)lua";

	std::set<std::string> ScopeNames(const ProfileLane& lane)
	{
		std::set<std::string> names;
		for (const ProfileSample& sample : lane.Samples)
			names.insert(Profiler::GetScopeInfo(sample.Scope).Name);
		return names;
	}

}

TEST_SUITE("Profiler")
{
	TEST_CASE("Profiler: a slow script shows up under its own asset and entity")
	{
		ScopedTestClock clock;
		ScriptingFixture fixture;
		ProfilerTestFixture profiler;
		const AssetHandle slow = fixture.AddScript("Slow", SlowSource);
		const AssetHandle fast = fixture.AddScript("Fast", FastSource);
		const AssetHandle pinger = fixture.AddScript("Pinger", PingerSource);
		const Entity goblin = fixture.CreateEntityWithScripts("Goblin", { slow });
		const Entity orc = fixture.CreateEntityWithScripts("Orc", { slow, fast, pinger });
		Scene& scene = fixture.GetScene();
		Profiler::SetContextNamer([&scene](uint64_t context) {
			const Entity entity = scene.GetEntityByUUID(UUID(context));
			return entity ? entity.GetName() : std::string();
		});
		fixture.Start();
		fixture.Step(1); // OnStart runs and the coroutine starts

		Profiler::SetEnabled(true);
		constexpr size_t Frames = 3;
		for (size_t frame = 0; frame < Frames; frame++)
		{
			ProfileFrameScope scope;
			fixture.Step(1);
		}
		Profiler::SetEnabled(false);

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == Frames);
		const ProfileScriptSummary scripts = SummarizeScripts(history, 0, Frames);
		REQUIRE(scripts.Scripts.size() == 3);
		// Slow: OnUpdate 5 ms + OnFixedUpdate 0.5 ms (one fixed step a frame), on two entities.
		CHECK(scripts.Scripts[0].Script == "Assets/Scripts/Slow.lua");
		CHECK(scripts.Scripts[0].Total.Average == doctest::Approx(11.0));
		CHECK(scripts.Scripts[0].Entities == 2);
		// Fast: OnUpdate 1 ms, its coroutine 2 ms, Ping 3 ms.
		CHECK(scripts.Scripts[1].Script == "Assets/Scripts/Fast.lua");
		CHECK(scripts.Scripts[1].Total.Average == doctest::Approx(6.0));
		std::set<std::string> callbacks;
		for (const ProfileScriptCallbackStats& callback : scripts.Scripts[1].Callbacks)
			callbacks.insert(callback.Callback);
		CHECK(callbacks == std::set<std::string>{ "OnUpdate", "Coroutine", "Ping" });

		REQUIRE(scripts.Instances.size() == 4);
		CHECK(scripts.Instances[0].Script == "Assets/Scripts/Fast.lua");
		CHECK(scripts.Instances[0].Entity == static_cast<uint64_t>(orc.GetUUID()));
		CHECK(scripts.Instances[0].EntityName == "Orc");
		CHECK(scripts.Instances[1].Total.Average == doctest::Approx(5.5));
		const std::set<std::string> slowEntities = { scripts.Instances[1].EntityName, scripts.Instances[2].EntityName };
		CHECK(slowEntities == std::set<std::string>{ "Goblin", "Orc" });
		CHECK(static_cast<uint64_t>(goblin.GetUUID()) != 0);

		// In the hierarchy, callbacks sit under the scripting system's phases.
		const std::set<std::string> names = ScopeNames(history.GetFrame(0).Lanes[0]);
		for (const char* expected : { "Scripting.Update", "Scripting.FixedUpdate", "Scripting.LateUpdate", "Slow.OnUpdate", "Slow.OnFixedUpdate", "Fast.Coroutine", "Fast.Ping" })
		{
			CAPTURE(expected);
			CHECK(names.contains(expected));
		}
		// A message to an instance without that method is not a call.
		CHECK_FALSE(names.contains("Slow.Ping"));
	}

	TEST_CASE("Profiler: script markers nest under their callback and are ended when a callback forgets them")
	{
		ScopedTestClock clock;
		ScriptingFixture fixture;
		ProfilerTestFixture profiler;
		ScriptLogCapture log;
		const AssetHandle marked = fixture.AddScript("Marked", R"lua(
			local Marked = {}
			function Marked:OnUpdate(dt)
				Profiler.BeginSample("Pathfinding")
				TestClock.Advance(4)
				Profiler.EndSample("Pathfinding")
				Profiler.Sample("Steering", function() TestClock.Advance(1) end)
				Profiler.BeginSample("Forgotten")
			end
			function Marked:OnLateUpdate(dt)
				-- The callback's samples ended with OnUpdate: nothing is open here.
				self.lateError = select(2, pcall(Profiler.EndSample))
			end
			return Marked)lua");
		const Entity entity = fixture.CreateEntityWithScripts("Walker", { marked });
		fixture.Start();
		Profiler::SetEnabled(true);
		for (int frame = 0; frame < 3; frame++)
		{
			ProfileFrameScope scope;
			fixture.Step(1);
		}
		Profiler::SetEnabled(false);

		// Reported once, naming the sample, the script and the entity, however often it happens.
		CHECK(log.Count("was not ended before the callback returned") == 1);
		CHECK(log.Contains({ "Profiler.BeginSample('Forgotten')", "Marked:OnUpdate", "Walker" }));
		CHECK(fixture.Run("return Scene.FindEntityByName('Walker'):GetScript('Marked').lateError").find("no sample is open") != std::string::npos);
		CHECK(fixture.GetSystem().GetInstanceFault(entity, 0) == nullptr);

		// In the recorded frame the markers are children of the callback.
		const ProfileLane& lane = Profiler::GetHistory().GetFrame(2).Lanes[0];
		std::optional<uint16_t> callbackDepth;
		std::set<std::string> children;
		for (const ProfileSample& sample : lane.Samples)
		{
			const ProfileScopeInfo info = Profiler::GetScopeInfo(sample.Scope);
			if (info.Name == "Marked.OnUpdate")
				callbackDepth = sample.Depth;
			else if (callbackDepth && sample.Depth == *callbackDepth + 1 && info.Kind == ProfileScopeKind::UserMarker)
			{
				children.insert(info.Name);
				if (info.Name == "Pathfinding")
					CHECK(sample.GetDuration() == 4 * ProfilerTestFixture::Millisecond);
			}
		}
		CHECK(children == std::set<std::string>{ "Pathfinding", "Steering", "Forgotten" });
	}

	TEST_CASE("Profiler: scripts run the same with the profiler off")
	{
		ScopedTestClock clock;
		ScriptingFixture fixture;
		ProfilerTestFixture profiler;
		const AssetHandle slow = fixture.AddScript("Slow", SlowSource);
		fixture.CreateEntityWithScripts("Goblin", { slow });
		fixture.Start();
		{
			ProfileFrameScope scope;
			fixture.Step(2);
		}
		CHECK(Profiler::GetHistory().GetFrameCount() == 0);
		CHECK(fixture.GetSystem().GetInstanceCount() == 1);
	}

	TEST_CASE("Profiler: a game stopped in the debugger is one long frame around the editor's frames")
	{
		// The editor's stop loop runs application frames of its own while the game is stopped mid-frame at a
		// breakpoint (Application::RunNestedFrame, each a profiler frame). They are published as they run;
		// the stopped frame is published when the game continues, with the stopped callback spanning them.
		ScriptingFixture fixture;
		ProfilerTestFixture profiler;
		TestDebugHost host;
		const AssetHandle script = fixture.AddScript("Stopper", R"lua(local Stopper = {}
function Stopper:OnUpdate(dt)
	local x = 1
	self.done = x
end
return Stopper
)lua");
		fixture.CreateEntityWithScripts("Stopped", { script });
		fixture.Start();
		std::vector<LuaBreakpointRequest> requests = { LuaBreakpointRequest{ 3 } };
		REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Stopper.lua", requests).IsOk());
		const ProfileScopeId editorWork = Profiler::RegisterScope("Test Editor While Stopped", ProfileCategory::Editor);
		constexpr int NestedFrames = 50;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
			for (int frame = 0; frame < NestedFrames; frame++)
			{
				ProfileFrameScope nested;
				ProfileScope work(editorWork);
				profiler.Advance(10);
			}
			static_cast<void>(debugger.Continue());
		});
		Profiler::SetEnabled(true);
		{
			ProfileFrameScope stopped;
			fixture.Step(1);
		}
		REQUIRE(host.GetStops().size() == 1);
		LuaDebugger::Get().ClearBreakpoints();

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == static_cast<size_t>(NestedFrames) + 1);
		for (size_t index = 0; index < static_cast<size_t>(NestedFrames); index++)
		{
			const ProfileFrame& nested = history.GetFrame(index);
			CHECK((nested.Flags & ProfileFrameFlags::Nested) != 0);
			CHECK(nested.GetDuration() == 10 * ProfilerTestFixture::Millisecond);
		}
		const ProfileFrame& outer = history.GetFrame(NestedFrames);
		CHECK((outer.Flags & ProfileFrameFlags::Nested) == 0);
		CHECK((outer.Flags & ProfileFrameFlags::Truncated) == 0);
		CHECK(outer.GetDuration() >= NestedFrames * 10 * ProfilerTestFixture::Millisecond);
		// The stopped callback spans the stop.
		bool spans = false;
		for (const ProfileSample& sample : outer.Lanes.at(0).Samples)
		{
			if (Profiler::GetScopeInfo(sample.Scope).Name == "Stopper.OnUpdate")
				spans = sample.GetDuration() >= NestedFrames * 10 * ProfilerTestFixture::Millisecond;
		}
		CHECK(spans);
		CHECK(fixture.Run("return Scene.FindEntityByName('Stopped'):GetScript('Stopper').done") == "1");
	}
}
