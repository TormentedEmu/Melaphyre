#include <doctest/doctest.h>

#include "Debug/ProfilerTestUtils.h"
#include "Editor/EditorTestUtils.h"

#include "Editor/EditorDebugger.h"
#include "EditorLayer.h"

#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

#include <functional>

// The debug.* commands and the editor's stop loop (Docs/Design/LuaDebugger.md §7): breakpoints, waits
// answered at the next stop, inspection, the commands refused while the game is stopped, and play.stop
// while stopped.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr std::string_view CounterScript = R"lua(local Counter = { Properties = { step = 1.0 } }
function Counter:OnUpdate(dt)
	local x = self.step
	Debug.Log("update " .. x)
	self.total = (self.total or 0) + x
end
function Counter:OnDestroy()
	Debug.Log("destroyed")
end
return Counter
)lua";

	// The editor's stop loop in tests: each stop calls the handler once (from the loop), which runs
	// commands and must continue or step; otherwise the test fails and the game continues.
	class StopLoop
	{
	public:
		using Handler = std::function<void()>;

		explicit StopLoop(EditorFixture& fixture)
			: m_Debugger(fixture.GetEditor().GetDebugger())
		{
			EditorDebugger::StopLoop loop;
			loop.Pump = [this] { Pump(); };
			m_Debugger.SetStopLoop(std::move(loop));
		}

		~StopLoop() { m_Debugger.SetStopLoop({}); }

		StopLoop(const StopLoop&) = delete;
		StopLoop& operator=(const StopLoop&) = delete;

		void SetHandler(Handler handler) { m_Handler = std::move(handler); }
		int GetStops() const { return m_Stops; }
	private:
		void Pump()
		{
			LuaDebugger& debugger = LuaDebugger::Get();
			const LuaStopInfo* stop = debugger.GetStop();
			if (!stop || stop->StopId == m_Handled)
			{
				FAIL_CHECK("the stop handler neither continued nor stepped");
				static_cast<void>(debugger.Continue());
				return;
			}
			m_Handled = stop->StopId;
			m_Stops++;
			if (m_Handler)
				m_Handler();
			else
				static_cast<void>(debugger.Continue());
		}
	private:
		EditorDebugger& m_Debugger;
		Handler m_Handler;
		uint64_t m_Handled = 0;
		int m_Stops = 0;
	};

	void SetUpCounter(EditorFixture& fixture)
	{
		fixture.WriteAsset("Assets/Scripts/Counter.lua", CounterScript);
		fixture.CreateEntity(Json{ { "name", "Counter" } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ "Counter" }) }, { "script", "Assets/Scripts/Counter.lua" } });
	}

	bool LogContains(uint64_t since, std::string_view text)
	{
		for (const LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(since))
		{
			if (entry.Message.find(text) != std::string::npos)
				return true;
		}
		return false;
	}

}

TEST_CASE("DebugCommands: breakpoints and bad arguments name the field")
{
	EditorFixture fixture;
	SetUpCounter(fixture);
	Json set = fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 3 } }, Json{ { "line", 4 }, { "logMessage", "x={x}" } }, Json{ { "line", 99 } } }) } });
	REQUIRE(set["breakpoints"].size() == 3);
	CHECK(set["breakpoints"][0]["verified"] == true);
	CHECK(set["breakpoints"][1]["logMessage"] == "x={x}");
	CHECK(set["breakpoints"][2]["verified"] == false);
	CHECK(fixture.Call("debug.getBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" } })["breakpoints"].size() == 3);
	CHECK(fixture.Call("debug.getBreakpoints", Json{ { "script", "Assets/Scripts/Other.lua" } })["breakpoints"].empty());

	const CommandError missing = fixture.Fail("debug.setBreakpoints", Json{ { "breakpoints", Json::array() } }, ErrorCode::InvalidParams);
	CHECK(missing.Message.find("script") != std::string::npos);
	const CommandError zero = fixture.Fail("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 0 } } }) } }, ErrorCode::InvalidParams);
	CHECK(zero.Data.dump().find("/breakpoints/0/line") != std::string::npos);
	const CommandError hits = fixture.Fail("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 3 }, { "hitCondition", "x" } } }) } }, ErrorCode::InvalidValue);
	CHECK(hits.Message.find("breakpoints[0].hitCondition") != std::string::npos);
	fixture.Fail("debug.setBreakpoints", Json{ { "script", "../Outside.lua" }, { "breakpoints", Json::array() } }, ErrorCode::InvalidValue);
	fixture.Fail("debug.stackTrace", Json::object(), ErrorCode::NotAllowed);
	fixture.Fail("debug.evaluate", Json::object(), ErrorCode::InvalidParams);
	fixture.Fail("debug.evaluate", Json{ { "expression", "1" } }, ErrorCode::NotAllowed);
	fixture.Fail("debug.continue", Json::object(), ErrorCode::WrongPlayMode);
	fixture.Fail("debug.continue", Json{ { "wait", Json::object() } }, ErrorCode::InvalidParams);
	fixture.Fail("debug.source", Json{ { "script", "Assets/Scripts/Missing.lua" } }, ErrorCode::AssetNotFound);
	Json source = fixture.Call("debug.source", Json{ { "script", "Assets/Scripts/Counter.lua" } });
	CHECK(source["running"] == false);
	CHECK(source["codeLines"].size() > 3);

	Json filters = fixture.Call("debug.setExceptionBreakpoints", Json{ { "uncaught", true } });
	CHECK(filters["uncaught"] == true);
	CHECK(fixture.Call("debug.getState")["exceptionFilters"]["uncaught"] == true);
	CHECK(fixture.Call("debug.getState")["state"] == "idle");
}

TEST_CASE("DebugCommands: a wait is answered at the stop, and the stopped game is inspected and changed")
{
	EditorFixture fixture;
	SetUpCounter(fixture);
	StopLoop loop(fixture);
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 4 } } }) } });
	fixture.Call("play.start", Json{ { "paused", true } });

	// A caller that can wait (JSON-RPC): the answer comes when the game stops.
	Ref<CommandAnswer> answer;
	CommandOptions options;
	options.DeferredAnswer = &answer;
	CHECK(fixture.Call("debug.continue", Json{ { "wait", Json{ { "frames", 30 } } } }, options)["deferred"] == true);
	REQUIRE(answer);
	CHECK_FALSE(answer->IsComplete());
	CHECK(fixture.GetEditor().GetDebugger().GetWaiterCount() == 1);

	bool inspected = false;
	loop.SetHandler([&] {
		REQUIRE(answer->IsComplete());
		const Json& result = answer->GetResult()->GetValue();
		CHECK(result["stopped"] == true);
		CHECK(result["reason"] == "breakpoint");
		CHECK(result["stop"]["script"] == "Assets/Scripts/Counter.lua");
		CHECK(result["stop"]["line"] == 4);
		CHECK(result["stop"]["entity"] == "Counter");
		CHECK(result["stop"]["stack"][0]["name"] == "Counter:OnUpdate");

		Json state = fixture.Call("debug.getState");
		CHECK(state["state"] == "stopped");
		CHECK(fixture.Call("debug.threads")["threads"].size() == 1);
		Json stack = fixture.Call("debug.stackTrace");
		CHECK(stack["frames"][0]["line"] == 4);
		CHECK(stack["total"] == 1);
		Json scopes = fixture.Call("debug.scopes");
		CHECK(scopes["scopes"][0]["name"] == "Locals");
		Json locals = fixture.Call("debug.variables", Json{ { "depth", 1 } });
		bool sawSelf = false;
		for (const Json& variable : locals["variables"])
		{
			if (variable["name"] == "self")
			{
				sawSelf = true;
				CHECK(variable["type"] == "Counter");
				CHECK(variable.contains("children"));
			}
		}
		CHECK(sawSelf);
		CHECK(fixture.Call("debug.evaluate", Json{ { "expression", "x * 10, self.step" } })["value"] == "10.0, 1.0");
		fixture.Fail("debug.evaluate", Json{ { "expression", "nope.field" } }, ErrorCode::LuaError);
		Json set = fixture.Call("debug.setVariable", Json{ { "name", "x" }, { "value", "41" } });
		CHECK(set["variable"]["value"] == "41");
		fixture.Fail("debug.setVariable", Json{ { "name", "missing" }, { "value", "1" } }, ErrorCode::LuaError);
		fixture.Fail("debug.variables", Json{ { "reference", 9999 } }, ErrorCode::InvalidValue);
		// Bad ids are bad arguments naming their field, not errors of the code run.
		const CommandError badFrame = fixture.Fail("debug.evaluate", Json{ { "expression", "1" }, { "frame", 999999 } }, ErrorCode::InvalidValue);
		CHECK(badFrame.Message.starts_with("frame:"));
		const CommandError badReference = fixture.Fail("debug.setVariable", Json{ { "reference", 9999 }, { "name", "x" }, { "value", "1" } }, ErrorCode::InvalidValue);
		CHECK(badReference.Message.starts_with("reference:"));
		fixture.Fail("debug.variables", Json{ { "scope", "Nowhere" } }, ErrorCode::NotFound);
		CHECK(fixture.Call("debug.source", Json{ { "script", "Assets/Scripts/Counter.lua" } })["running"] == true);

		// The game is frozen mid-frame: commands that would run its scripts or change it wait.
		const CommandError refused = fixture.Fail("entity.create", Json{ { "name", "Late" } }, ErrorCode::DebuggerStopped);
		CHECK(refused.Message.find("stopped in the Lua debugger") != std::string::npos);
		fixture.Fail("lua.exec", Json{ { "code", "return 1" } }, ErrorCode::DebuggerStopped);
		// Finished imports (a script changed on disk: hot reload) wait until the game continues.
		CHECK(fixture.GetEditor().GetAssetManager()->AreImportsHeld());
		fixture.Fail("play.step", Json::object(), ErrorCode::DebuggerStopped);
		// Read-only commands still run.
		CHECK(fixture.Call("play.state").contains("state"));
		CHECK(fixture.Call("debug.continue")["state"] == "running");
		inspected = true;
	});
	fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
	CHECK(inspected);
	CHECK(loop.GetStops() == 1);
	CHECK_FALSE(fixture.GetEditor().GetAssetManager()->AreImportsHeld());
	CHECK(fixture.GetEditor().GetDebugger().GetWaiterCount() == 0);
	// The assignment reached the game: total = 41 after the first update.
	CHECK(fixture.Call("lua.exec", Json{ { "code", "return Scene.FindEntityByName('Counter'):GetScript('Counter').total" } })["returns"][0] == 41);

	// A wait that runs out of frames without a stop.
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array() } });
	Ref<CommandAnswer> second;
	options.DeferredAnswer = &second;
	fixture.Call("debug.continue", Json{ { "wait", Json{ { "frames", 3 } } } }, options);
	fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
	REQUIRE(second->IsComplete());
	CHECK(second->GetResult()->GetValue()["stopped"] == false);
	CHECK(second->GetResult()->GetValue()["frames"] == 3);
	CHECK(second->GetResult()->GetValue()["reason"] == "frames");
}

TEST_CASE("DebugCommands: the profiler's commands run while stopped, except captures, which run game frames")
{
	ProfilerResetScope profiler;
	EditorFixture fixture;
	SetUpCounter(fixture);
	StopLoop loop(fixture);
	fixture.Call("profiler.start");
	// Frames in the history before the stop (the application loop's frames; the test makes its own).
	for (int frame = 0; frame < 3; frame++)
	{
		ProfileFrameScope scope;
		fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
	}
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 4 } } }) } });
	fixture.Call("play.start");

	bool inspected = false;
	loop.SetHandler([&] {
		// Looking at a slow frame while the game is stopped: the read commands answer.
		CHECK(fixture.Call("profiler.getState")["recording"] == true);
		CHECK(fixture.Call("profiler.getSummary", Json{ { "source", "history" } })["frames"].get<int>() >= 3);
		CHECK(fixture.Call("profiler.getFrame", Json{ { "source", "history" } }).contains("threads"));
		CHECK(fixture.Call("profiler.getScripts", Json{ { "source", "history" } }).contains("scripts"));
		CHECK(fixture.Call("profiler.select", Json{ { "tab", "timeline" } })["view"]["tab"] == "timeline");
		CHECK(fixture.Call("profiler.save", Json{ { "path", "Captures/WhileStopped.mprof" }, { "source", "history" } })["frames"].get<int>() >= 3);
		// A capture steps or records game frames: it waits until the game continues.
		fixture.Fail("profiler.capture", Json{ { "frames", 5 } }, ErrorCode::DebuggerStopped);
		fixture.Call("debug.continue");
		inspected = true;
	});
	{
		ProfileFrameScope stopped;
		fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
	}
	CHECK(inspected);
	CHECK(loop.GetStops() == 1);
	LuaDebugger::Get().ClearBreakpoints();
	fixture.Call("play.stop");
}

TEST_CASE("DebugCommands: waits of callers that cannot wait run their frames, steps end a play.step early")
{
	EditorFixture fixture;
	SetUpCounter(fixture);
	StopLoop loop(fixture);
	fixture.Call("play.start", Json{ { "paused", true } });

	Json frames = fixture.Call("debug.continue", Json{ { "wait", Json{ { "frames", 5 } } } });
	CHECK(frames["stopped"] == false);
	CHECK(frames["frames"] == 5);
	Json seconds = fixture.Call("debug.continue", Json{ { "wait", Json{ { "seconds", 0.05 } } } });
	CHECK(seconds["reason"] == "seconds");

	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 4 }, { "hitCondition", "2" } } }) } });
	std::vector<std::string> lines;
	loop.SetHandler([&] {
		const LuaStopInfo* stop = LuaDebugger::Get().GetStop();
		lines.push_back(std::to_string(stop->Line));
		if (lines.size() == 1)
			fixture.Call("debug.stepOver");
		else
			fixture.Call("debug.continue");
	});
	const uint64_t frameBefore = fixture.GetEditor().GetPlayFrame();
	Json stepped = fixture.Call("play.step", Json{ { "frames", 10 } });
	// The second frame stopped (hit 2), the step went to line 5 in the same frame, and play.step ended
	// after that frame.
	CHECK(lines == std::vector<std::string>{ "4", "5" });
	CHECK(fixture.GetEditor().GetPlayFrame() == frameBefore + 2);
	CHECK(stepped["frame"] == frameBefore + 2);

	// A pause with a wait stops at the next line.
	loop.SetHandler([&] { fixture.Call("debug.continue"); });
	Json paused = fixture.Call("debug.pause", Json{ { "wait", Json{ { "frames", 5 } } } });
	CHECK(paused["stopped"] == true);
	CHECK(paused["reason"] == "pause");
	CHECK(paused["stop"]["line"] == 3);
}

TEST_CASE("DebugCommands: play.stop while stopped ends the scripts without running more of them")
{
	EditorFixture fixture;
	SetUpCounter(fixture);
	StopLoop loop(fixture);
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 4 } } }) } });
	fixture.Call("play.start", Json{ { "paused", true } });
	const std::string before = fixture.SerializeScene();
	const uint64_t since = Log::GetBuffer()->GetLatestSequence();
	const uint64_t faults = ScriptEngine::GetFaultCount();
	Json stopping;
	loop.SetHandler([&] { stopping = fixture.Call("play.stop"); });
	const CommandResult stepped = fixture.Run("play.step", Json{ { "frames", 3 } });
	CHECK(stepped.IsOk());
	CHECK(stopping["stopping"] == true);
	// Play stopped once the scripts had unwound (after the command): no update line, no OnDestroy.
	CHECK_FALSE(fixture.GetEditor().IsPlaying());
	CHECK_FALSE(LuaDebugger::Get().IsAborting());
	CHECK_FALSE(LogContains(since, "update"));
	CHECK_FALSE(LogContains(since, "destroyed"));
	CHECK(ScriptEngine::GetFaultCount() == faults);
	CHECK(fixture.SerializeScene() == before);
	CHECK(fixture.Call("debug.getState")["state"] == "idle");

	// Playing again works, and the breakpoint still stops.
	fixture.Call("play.start", Json{ { "paused", true } });
	loop.SetHandler([&] { fixture.Call("debug.continue"); });
	fixture.Call("play.step", Json{ { "frames", 1 } });
	CHECK(loop.GetStops() == 2);
}

TEST_CASE("DebugCommands: a pause that no script line reached ends with play")
{
	EditorFixture fixture;
	fixture.WriteAsset("Assets/Scripts/Quiet.lua", "local Quiet = {}\nfunction Quiet:OnUpdate(dt)\n\tself.t = dt\nend\nreturn Quiet\n");
	fixture.CreateEntity(Json{ { "name", "Quiet" } });
	fixture.Call("lua.attach", Json{ { "entities", Json::array({ "Quiet" }) }, { "script", "Assets/Scripts/Quiet.lua" } });
	StopLoop loop(fixture);
	fixture.Call("play.start", Json{ { "paused", true } });
	// Paused play runs no script line, and stopping it runs none either (no OnDisable or OnDestroy).
	Json paused = fixture.Call("debug.pause");
	CHECK(paused["pausePending"] == true);
	CHECK(paused["stop"].is_null());
	fixture.Call("play.stop");
	CHECK(fixture.Call("debug.getState")["pausePending"] == false);
	// The next play does not stop at its first line.
	fixture.Call("play.start", Json{ { "paused", true } });
	fixture.Call("play.step", Json{ { "frames", 1 } });
	CHECK(loop.GetStops() == 0);
}

TEST_CASE("DebugCommands: a breakpoint hit by lua.exec stops inside the command")
{
	EditorFixture fixture;
	fixture.WriteAsset("Assets/Scripts/Adder.lua", R"lua(local Adder = {}
function Adder:Add(value)
	local sum = (self.sum or 0) + value
	self.sum = sum
	return sum
end
return Adder
)lua");
	fixture.CreateEntity(Json{ { "name", "Adder" } });
	fixture.Call("lua.attach", Json{ { "entities", Json::array({ "Adder" }) }, { "script", "Assets/Scripts/Adder.lua" } });
	StopLoop loop(fixture);
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Adder.lua" }, { "breakpoints", Json::array({ Json{ { "line", 4 } } }) } });
	fixture.Call("play.start", Json{ { "paused", true } });

	bool inspected = false;
	loop.SetHandler([&] {
		Json stack = fixture.Call("debug.stackTrace");
		CHECK(stack["frames"][0]["script"] == "Assets/Scripts/Adder.lua");
		CHECK(stack["frames"][0]["line"] == 4);
		CHECK(fixture.Call("debug.evaluate", Json{ { "expression", "sum" } })["value"] == "5");
		// The command that hit the breakpoint is still running: another one is refused.
		fixture.Fail("lua.exec", Json{ { "code", "return 1" } }, ErrorCode::DebuggerStopped);
		fixture.Call("debug.setVariable", Json{ { "name", "sum" }, { "value", "6" } });
		fixture.Call("debug.continue");
		inspected = true;
	});
	Json result = fixture.Call("lua.exec", Json{ { "code", "return Scene.FindEntityByName('Adder'):GetScript('Adder'):Add(5)" } });
	CHECK(inspected);
	CHECK(loop.GetStops() == 1);
	CHECK(result["returns"][0] == 6);
	CHECK(fixture.Call("debug.getState")["state"] == "running");
}

TEST_CASE("DebugCommands: a breakpoint while play starts, and play.stop there")
{
	EditorFixture fixture;
	fixture.WriteAsset("Assets/Scripts/Loader.lua", R"lua(local Loader = {}
function Loader:OnCreate()
	Debug.Log("creating " .. self.entity.name)
	Debug.Log("created " .. self.entity.name)
end
function Loader:OnStart()
	Debug.Log("started " .. self.entity.name)
end
return Loader
)lua");
	fixture.CreateEntity(Json{ { "name", "First" } });
	fixture.CreateEntity(Json{ { "name", "Second" } });
	fixture.Call("lua.attach", Json{ { "entities", Json::array({ "First", "Second" }) }, { "script", "Assets/Scripts/Loader.lua" } });
	StopLoop loop(fixture);
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Loader.lua" }, { "breakpoints", Json::array({ Json{ { "line", 4 } } }) } });
	const std::string before = fixture.SerializeScene();
	const uint64_t since = Log::GetBuffer()->GetLatestSequence();
	const uint64_t faults = ScriptEngine::GetFaultCount();

	// The scene's load stops in the first OnCreate; play.stop there ends the load without scripts.
	Json stopping;
	loop.SetHandler([&] {
		CHECK(LuaDebugger::Get().GetStop()->Line == 4);
		stopping = fixture.Call("play.stop");
	});
	const CommandResult started = fixture.Run("play.start", Json{ { "paused", true } });
	CHECK(started.IsOk());
	CHECK(loop.GetStops() == 1);
	CHECK(stopping["stopping"] == true);
	CHECK_FALSE(fixture.GetEditor().IsPlaying());
	CHECK_FALSE(LuaDebugger::Get().IsAborting());
	CHECK(LogContains(since, "creating First"));
	CHECK_FALSE(LogContains(since, "created First"));
	CHECK_FALSE(LogContains(since, "started First"));
	CHECK(ScriptEngine::GetFaultCount() == faults);
	CHECK(fixture.SerializeScene() == before);

	// The next play runs normally once the breakpoint is continued.
	loop.SetHandler([&] { fixture.Call("debug.continue"); });
	fixture.Call("play.start", Json{ { "paused", true } });
	fixture.Call("play.step", Json{ { "frames", 1 } });
	CHECK(loop.GetStops() == 3);
	CHECK(LogContains(since, "started Second"));
}

TEST_CASE("DebugCommands: without a stop loop the game does not stop")
{
	EditorFixture fixture;
	SetUpCounter(fixture);
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Counter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 4 } } }) } });
	fixture.Call("play.start", Json{ { "paused", true } });
	const uint64_t since = Log::GetBuffer()->GetLatestSequence();
	fixture.Call("play.step", Json{ { "frames", 2 } });
	CHECK(LogContains(since, "did not stop at Assets/Scripts/Counter.lua:4"));
	CHECK(LogContains(since, "update 1"));
}

TEST_CASE("DebugCommands: the debug adapter starts and stops")
{
	EditorFixture fixture;
	Json started = fixture.Call("debug.startAdapter", Json{ { "port", 0 } });
	CHECK(started["running"] == true);
	CHECK(started["port"].get<int>() > 0);
	CHECK(fixture.Call("debug.getState")["adapter"]["running"] == true);
	// Starting again on the same (or any) port keeps the running server.
	CHECK(fixture.Call("debug.startAdapter", Json{ { "port", 0 } })["port"] == started["port"]);
	CHECK(fixture.Call("debug.stopAdapter")["running"] == false);
	CHECK(fixture.Call("debug.getState")["adapter"]["running"] == false);

	// A client ending its debuggee stops play after the adapter's messages, not inside their handling
	// (ending play runs scripts, which may stop in the debugger).
	fixture.Call("play.start", Json{ { "paused", true } });
	EditorDebugger& debugger = fixture.GetEditor().GetDebugger();
	debugger.TerminateDebuggee();
	CHECK(fixture.GetEditor().IsPlaying());
	debugger.PumpAdapter();
	CHECK_FALSE(fixture.GetEditor().IsPlaying());
}

TEST_CASE("DebugCommands: play.stop works while stopped inside an atomic batch")
{
	EditorFixture fixture;
	fixture.WriteAsset("Assets/Scripts/Waker.lua", "local Waker = {}\nfunction Waker:OnCreate()\n\tDebug.Log('created ' .. self.entity.name)\nend\nreturn Waker\n");
	fixture.CreateEntity(Json{ { "name", "Late" } });
	StopLoop loop(fixture);
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Waker.lua" }, { "breakpoints", Json::array({ Json{ { "line", 3 } } }) } });
	fixture.Call("play.start", Json{ { "paused", true } });

	// The batch's step attaches the script in play mode, which runs OnCreate at once and stops there:
	// play.stop (and play.pause) still run.
	Json stopping;
	Json pausing;
	loop.SetHandler([&] {
		pausing = fixture.Call("play.pause", Json{ { "paused", true } });
		stopping = fixture.Call("play.stop");
	});
	const uint64_t since = Log::GetBuffer()->GetLatestSequence();
	const CommandResult batch = fixture.Run("editor.batch", Json::parse(R"({"steps":[{"method":"lua.attach","params":{"entities":["Late"],"script":"Assets/Scripts/Waker.lua"}}]})"));
	CHECK(loop.GetStops() == 1);
	CHECK(pausing.contains("state"));
	CHECK(stopping["stopping"] == true);
	CHECK(batch.IsOk());
	// Play stopped after the batch; the stopped OnCreate never logged.
	CHECK_FALSE(fixture.GetEditor().IsPlaying());
	CHECK_FALSE(LogContains(since, "created Late"));
}

TEST_CASE("DebugCommands: a debug adapter client keeps a headless editor from its idle timeout")
{
	// Synthetic times: no waiting.
	const std::chrono::steady_clock::time_point start{};
	EditorLayer::IdleState idle;
	idle.LastRemoteActivity = start;
	idle.LastAdapterActivity = start;
	CHECK(EditorLayer::IsIdleFor(idle, start + std::chrono::seconds(61), 60.0));
	CHECK_FALSE(EditorLayer::IsIdleFor(idle, start + std::chrono::seconds(59), 60.0));
	// A connected client keeps it alive however quiet it is: a remote one or a debug adapter one.
	idle.AdapterClient = true;
	CHECK_FALSE(EditorLayer::IsIdleFor(idle, start + std::chrono::hours(1), 60.0));
	idle.AdapterClient = false;
	idle.RemoteConnections = 1;
	CHECK_FALSE(EditorLayer::IsIdleFor(idle, start + std::chrono::hours(1), 60.0));
	// Recent adapter traffic counts like remote traffic.
	idle.RemoteConnections = 0;
	idle.LastAdapterActivity = start + std::chrono::seconds(50);
	CHECK_FALSE(EditorLayer::IsIdleFor(idle, start + std::chrono::seconds(61), 60.0));
	CHECK(EditorLayer::IsIdleFor(idle, start + std::chrono::seconds(111), 60.0));
}
