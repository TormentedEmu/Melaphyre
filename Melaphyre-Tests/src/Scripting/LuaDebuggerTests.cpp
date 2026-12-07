#include <doctest/doctest.h>

#include "Scripting/LuaDebuggerTestUtils.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaCoroutineScheduler.h"
#include "Melaphyre/Scripting/Lua/LuaInternals.h"
#include "Melaphyre/Scripting/ScriptUIBridge.h"
#include "Melaphyre/UI/UIEventSystem.h"

#include <chrono>
#include <functional>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// The Lua debugger driven in-process (Docs/Design/LuaDebugger.md §10): a test host plays the part of
// the editor's stop loop, so every stop calls the test's handler, which inspects and then continues or
// steps. Line numbers in the scripts below are the first line of each raw string.

namespace {

	class OutputRecorder final : public ILuaDebugListener
	{
	public:
		OutputRecorder() { LuaDebugger::Get().AddListener(this); }
		~OutputRecorder() override { LuaDebugger::Get().RemoveListener(this); }

		OutputRecorder(const OutputRecorder&) = delete;
		OutputRecorder& operator=(const OutputRecorder&) = delete;

		void OnDebugOutput(std::string_view text, [[maybe_unused]] std::string_view path, [[maybe_unused]] int line) override { Messages.emplace_back(text); }
		void OnBreakpointChanged(const LuaBreakpoint& breakpoint) override { Changed.push_back(breakpoint); }
		void OnBreakpointAdded(const LuaBreakpoint& breakpoint) override { Added.push_back(breakpoint); }
		void OnBreakpointRemoved(const LuaBreakpoint& breakpoint) override { Removed.push_back(breakpoint); }

		std::vector<std::string> Messages;
		std::vector<LuaBreakpoint> Changed;
		std::vector<LuaBreakpoint> Added;
		std::vector<LuaBreakpoint> Removed;
	};

	std::vector<LuaBreakpoint> SetLines(std::string_view path, std::initializer_list<int> lines)
	{
		std::vector<LuaBreakpointRequest> requests;
		for (int line : lines)
			requests.push_back(LuaBreakpointRequest{ line });
		Result<std::vector<LuaBreakpoint>> set = LuaDebugger::Get().SetBreakpoints(path, requests);
		REQUIRE_MESSAGE(set.IsOk(), (set.IsOk() ? std::string() : set.GetError()));
		return *set;
	}

	std::string Evaluate(LuaDebugger& debugger, std::string_view expression, std::optional<uint32_t> frame = std::nullopt)
	{
		Result<LuaEvaluation> result = debugger.Evaluate(expression, frame);
		INFO("evaluate: " << expression);
		REQUIRE_MESSAGE(result.IsOk(), (result.IsOk() ? std::string() : result.GetError()));
		return result->Value;
	}

	const LuaVariable* FindVariable(const std::vector<LuaVariable>& variables, std::string_view name)
	{
		for (const LuaVariable& variable : variables)
		{
			if (variable.Name == name)
				return &variable;
		}
		return nullptr;
	}

	std::vector<LuaVariable> ScopeVariables(LuaDebugger& debugger, std::string_view scopeName, uint32_t frameId)
	{
		Result<std::vector<LuaScope>> scopes = debugger.GetScopes(frameId);
		REQUIRE(scopes.IsOk());
		for (const LuaScope& scope : *scopes)
		{
			if (scope.Name == scopeName)
			{
				Result<std::vector<LuaVariable>> variables = debugger.GetVariables(scope.VariablesReference);
				REQUIRE(variables.IsOk());
				return *variables;
			}
		}
		FAIL("no scope " << scopeName);
		return {};
	}

	uint32_t TopFrameId(LuaDebugger& debugger, const LuaStopInfo& stop)
	{
		Result<LuaStackTrace> trace = debugger.GetStackTrace(stop.ThreadId);
		REQUIRE(trace.IsOk());
		for (const LuaStackFrame& frame : trace->Frames)
		{
			if (!frame.Native)
				return frame.Id;
		}
		FAIL("no Lua frame");
		return 0;
	}

	int ThreadHookMask(lua_State* thread)
	{
		return lua_gethookmask(thread);
	}

	// Line numbers: 1 is the first line of the string.
	constexpr const char* StepperSource = R"lua(local Stepper = {}
local function Add(a, b)
	local sum = a + b
	return sum
end
local function Tail(n)
	return Add(n, 1)
end
function Stepper:OnStart()
	local x = 1
	x = Add(x, 2)
	x = Tail(x)
	self.result = x
end
return Stepper
)lua";

}

TEST_CASE("LuaDebugger: a breakpoint stops at its line with the script and entity named")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	const AssetHandle script = fixture.AddScript("Stepper", StepperSource);
	fixture.CreateEntityWithScripts("Hero", { script });
	const std::vector<LuaBreakpoint> set = SetLines("Assets/Scripts/Stepper.lua", { 10 });
	REQUIRE(set.size() == 1);
	CHECK(set[0].Verified);
	CHECK(set[0].Line == 10);

	fixture.Step(1);
	REQUIRE(host.GetStops().size() == 1);
	const LuaStopInfo& stop = host.GetStops()[0];
	CHECK(stop.Reason == LuaStopReason::Breakpoint);
	CHECK(stop.Path == "Assets/Scripts/Stepper.lua");
	CHECK(stop.Line == 10);
	CHECK(stop.Entity == "Hero");
	CHECK(stop.Script == "Stepper");
	REQUIRE(stop.Breakpoints.size() == 1);
	CHECK(stop.Breakpoints[0] == set[0].Id);
	CHECK(stop.Description == "Breakpoint at Assets/Scripts/Stepper.lua:10");
	CHECK(host.GetStoppedCalls() == 1);
	CHECK(host.GetResumedCalls() == 1);
	CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Stepper').result") == "4");
	CHECK(LuaDebugger::Get().GetBreakpoints()[0].Hits == 1);
}

TEST_CASE("LuaDebugger: breakpoints move to the next line with code or are unverified")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Stepper", StepperSource);
	// 1: code, 5: "end" of Add (its return), 16: past the end of the file.
	const std::vector<LuaBreakpoint> set = SetLines("Assets/Scripts/Stepper.lua", { 1, 5, 16 });
	REQUIRE(set.size() == 3);
	CHECK(set[0].Verified);
	CHECK(set[0].Line == 1);
	CHECK(set[1].Verified);
	CHECK(set[1].Line == 5);
	CHECK_FALSE(set[2].Verified);
	CHECK(set[2].Message.find("no code at or after line 16") != std::string::npos);

	// A blank line binds to the next code line.
	fixture.AddScript("Gap", "local Gap = {}\n\n\nfunction Gap:OnStart()\n\tself.x = 1\nend\nreturn Gap\n");
	const std::vector<LuaBreakpoint> gap = SetLines("Assets/Scripts/Gap.lua", { 2 });
	CHECK(gap[0].Verified);
	CHECK(gap[0].Line == 4);

	const std::vector<LuaBreakpoint> missing = SetLines("Assets/Scripts/Missing.lua", { 3 });
	CHECK_FALSE(missing[0].Verified);
	CHECK(missing[0].Message.find("no script 'Assets/Scripts/Missing.lua'") != std::string::npos);

	fixture.AddScript("Broken", "local x = = 1\n");
	const std::vector<LuaBreakpoint> broken = SetLines("Assets/Scripts/Broken.lua", { 1 });
	CHECK_FALSE(broken[0].Verified);

	LuaBreakpointRequest bad;
	bad.Line = 0;
	Result<std::vector<LuaBreakpoint>> refused = LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Stepper.lua", std::span(&bad, 1));
	REQUIRE(refused.IsError());
	CHECK(refused.GetError().find("breakpoints[0].line") != std::string::npos);
	bad.Line = 3;
	bad.HitCondition = "often";
	refused = LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Stepper.lua", std::span(&bad, 1));
	REQUIRE(refused.IsError());
	CHECK(refused.GetError().find("breakpoints[0].hitCondition") != std::string::npos);
	// Counts that could never stop are refused like %0; >=0 and >0 are fine.
	for (const char* never : { "0", "==0", "%0" })
	{
		bad.HitCondition = never;
		CHECK(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Stepper.lua", std::span(&bad, 1)).IsError());
	}
	for (const char* fine : { ">=0", ">0", "1", "==1" })
	{
		bad.HitCondition = fine;
		CHECK(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Stepper.lua", std::span(&bad, 1)).IsOk());
	}
	bad.HitCondition.clear();
	bad.LogMessage = "value {x";
	refused = LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Stepper.lua", std::span(&bad, 1));
	REQUIRE(refused.IsError());
	CHECK(refused.GetError().find("breakpoints[0].logMessage") != std::string::npos);
	refused = LuaDebugger::Get().SetBreakpoints("../Outside.lua", {});
	CHECK(refused.IsError());
	refused = LuaDebugger::Get().SetBreakpoints("C:/Project/Assets/A.lua", {});
	CHECK(refused.IsError());

	// A condition that does not compile is reported, not bound.
	LuaBreakpointRequest condition;
	condition.Line = 3;
	condition.Condition = "a ==";
	Result<std::vector<LuaBreakpoint>> conditional = LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Stepper.lua", std::span(&condition, 1));
	REQUIRE(conditional.IsOk());
	CHECK_FALSE((*conditional)[0].Verified);
	CHECK((*conditional)[0].Message.find("condition") != std::string::npos);
}

TEST_CASE("LuaDebugger: conditions, hit counts and logpoints")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	OutputRecorder output;
	fixture.AddScript("Loop", R"lua(local Loop = {}
function Loop:OnStart()
	local total = 0
	for i = 1, 6 do
		total = total + i
	end
	self.total = total
end
return Loop
)lua");
	fixture.CreateEntityWithScripts("Looper", { fixture.GetAssets().FindScript("Assets/Scripts/Loop.lua").value_or(0) });

	SUBCASE("a condition stops only when it is true")
	{
		LuaBreakpointRequest request;
		request.Line = 5;
		request.Condition = "i == 4";
		REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Loop.lua", std::span(&request, 1)).IsOk());
		std::string seen;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
			seen = Evaluate(debugger, "i") + "," + Evaluate(debugger, "total");
			static_cast<void>(debugger.Continue());
		});
		fixture.Step(1);
		CHECK(host.GetStops().size() == 1);
		CHECK(seen == "4,6");
	}

	SUBCASE("hit conditions count the hits")
	{
		LuaBreakpointRequest request;
		request.Line = 5;
		request.HitCondition = "%2";
		REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Loop.lua", std::span(&request, 1)).IsOk());
		std::vector<std::string> values;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
			values.push_back(Evaluate(debugger, "i"));
			static_cast<void>(debugger.Continue());
		});
		fixture.Step(1);
		CHECK(values == std::vector<std::string>{ "2", "4", "6" });
		CHECK(LuaDebugger::Get().GetBreakpoints()[0].Hits == 6);
	}

	SUBCASE("the Nth hit and from the Nth hit on")
	{
		LuaBreakpointRequest exact;
		exact.Line = 5;
		exact.HitCondition = "3";
		LuaBreakpointRequest after;
		after.Line = 4;
		after.HitCondition = ">=6";
		std::vector<LuaBreakpointRequest> requests = { exact, after };
		REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Loop.lua", requests).IsOk());
		std::vector<int> lines;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
			lines.push_back(stop.Line);
			static_cast<void>(debugger.Continue());
		});
		fixture.Step(1);
		// Line 4 (the loop header) runs 7 times: hits 6 and 7 stop.
		CHECK(std::count(lines.begin(), lines.end(), 5) == 1);
		CHECK(std::count(lines.begin(), lines.end(), 4) == 2);
	}

	SUBCASE("logpoints log and never stop")
	{
		LuaBreakpointRequest request;
		request.Line = 5;
		request.LogMessage = "i={i} total={total} {{braces}} {nope.field}";
		REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Loop.lua", std::span(&request, 1)).IsOk());
		fixture.Step(1);
		CHECK(host.GetStops().empty());
		REQUIRE(output.Messages.size() == 6);
		CHECK(output.Messages[0].starts_with("i=1 total=0 {braces} {error: "));
		CHECK(output.Messages[5].starts_with("i=6 total=15 {braces}"));
		CHECK(fixture.Run("return Scene.FindEntityByName('Looper'):GetScript('Loop').total") == "21");
	}

	SUBCASE("a failing condition stops and says why")
	{
		LuaBreakpointRequest request;
		request.Line = 5;
		request.Condition = "nope.field > 1";
		REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Loop.lua", std::span(&request, 1)).IsOk());
		host.SetHandler([](LuaDebugger& debugger, const LuaStopInfo&) {
			static_cast<void>(debugger.SetBreakpoints("Assets/Scripts/Loop.lua", {}));
			static_cast<void>(debugger.Continue());
		});
		fixture.Step(1);
		REQUIRE(host.GetStops().size() == 1);
		CHECK(host.GetStops()[0].ExceptionText.find("the breakpoint condition 'nope.field > 1' failed") != std::string::npos);
	}
}

TEST_CASE("LuaDebugger: stepping over, into and out of calls, returns and tail calls")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	const AssetHandle script = fixture.AddScript("Stepper", StepperSource);
	fixture.CreateEntityWithScripts("Hero", { script });
	SetLines("Assets/Scripts/Stepper.lua", { 10 });

	SUBCASE("over, in, over a return, in through a tail call, out of it")
	{
		const std::vector<LuaStepKind> steps = { LuaStepKind::Over, LuaStepKind::In, LuaStepKind::Over, LuaStepKind::Over, LuaStepKind::In, LuaStepKind::In, LuaStepKind::Out };
		size_t next = 0;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
			if (next < steps.size())
				REQUIRE(debugger.Step(steps[next++]).IsOk());
			else
				static_cast<void>(debugger.Continue());
		});
		fixture.Step(1);
		CHECK(host.GetStopLines() == std::vector<int>{ 10, 11, 3, 4, 12, 7, 3, 13 });
		CHECK(host.GetStops()[2].Reason == LuaStopReason::Step);
	}

	SUBCASE("over a tail call returns to the caller")
	{
		const std::vector<LuaStepKind> steps = { LuaStepKind::Over, LuaStepKind::Over, LuaStepKind::In, LuaStepKind::Over };
		size_t next = 0;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
			if (next < steps.size())
				REQUIRE(debugger.Step(steps[next++]).IsOk());
			else
				static_cast<void>(debugger.Continue());
		});
		fixture.Step(1);
		CHECK(host.GetStopLines() == std::vector<int>{ 10, 11, 12, 7, 13 });
	}

	SUBCASE("out of the outermost frame stops at the next line anywhere")
	{
		fixture.AddScript("Next", "local Next = {}\nfunction Next:OnStart()\n\tself.ran = true\nend\nreturn Next\n");
		fixture.CreateEntityWithScripts("Second", { fixture.GetAssets().FindScript("Assets/Scripts/Next.lua").value_or(0) });
		size_t stops = 0;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
			if (stops++ == 0)
				REQUIRE(debugger.Step(LuaStepKind::Out).IsOk());
			else
				static_cast<void>(debugger.Continue());
		});
		fixture.Step(1);
		REQUIRE(host.GetStops().size() == 2);
		CHECK(host.GetStops()[1].Path == "Assets/Scripts/Next.lua");
		CHECK(host.GetStops()[1].Line == 3);
	}
}

TEST_CASE("LuaDebugger: stepping over an error lands where it is caught")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Catcher", R"lua(local Catcher = {}
local function Fail()
	error("boom")
end
function Catcher:OnStart()
	local ok = pcall(Fail)
	self.ok = ok
end
return Catcher
)lua");
	fixture.CreateEntityWithScripts("Catcher", { fixture.GetAssets().FindScript("Assets/Scripts/Catcher.lua").value_or(0) });
	SetLines("Assets/Scripts/Catcher.lua", { 3 });
	size_t stops = 0;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
		if (stops++ == 0)
			REQUIRE(debugger.Step(LuaStepKind::Over).IsOk());
		else
			static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	CHECK(host.GetStopLines() == std::vector<int>{ 3, 7 });
	CHECK(fixture.Run("return Scene.FindEntityByName('Catcher'):GetScript('Catcher').ok") == "false");
}

TEST_CASE("LuaDebugger: stepping over a coroutine wait stops in the same coroutine when it resumes")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Waiter", R"lua(local Waiter = { }
function Waiter:OnStart()
	self.updates = 0
	self:StartCoroutine(function()
		local a = 1
		Coroutine.WaitForFrames(2)
		local b = a + 1
		self.done = b
	end)
	self.started = true
end
function Waiter:OnUpdate(dt)
	self.updates = self.updates + 1
end
return Waiter
)lua");
	fixture.CreateEntityWithScripts("Waiter", { fixture.GetAssets().FindScript("Assets/Scripts/Waiter.lua").value_or(0) });
	SetLines("Assets/Scripts/Waiter.lua", { 6 });
	std::vector<std::string> updatesAtStop;
	std::vector<uint32_t> threads;
	size_t stops = 0;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
		threads.push_back(stop.ThreadId);
		updatesAtStop.push_back(Evaluate(debugger, "self.updates"));
		if (stops++ == 0)
			REQUIRE(debugger.Step(LuaStepKind::Over).IsOk());
		else
			static_cast<void>(debugger.Continue());
	});
	fixture.Step(5);
	CHECK(host.GetStopLines() == std::vector<int>{ 6, 7 });
	REQUIRE(threads.size() == 2);
	CHECK(threads[0] != 1);
	CHECK(threads[0] == threads[1]);
	// Other code (OnUpdate) ran while the coroutine waited, without stopping the step.
	CHECK(updatesAtStop[0] == "0");
	CHECK(updatesAtStop[1] != "0");

	// The coroutine is listed as a thread with its owner, and its stack belongs to the behaviour.
	const std::vector<LuaThreadInfo> threadsWhileRunning = LuaDebugger::Get().GetThreads();
	CHECK(threadsWhileRunning.size() == 1);
}

TEST_CASE("LuaDebugger: threads and stacks of a stop inside a coroutine")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Spawner", R"lua(local Spawner = { }
function Spawner:OnStart()
	self:StartCoroutine(function()
		Coroutine.WaitForFrames(1)
		local here = self ~= nil
	end)
	self.waiter = self:StartCoroutine(function()
		Coroutine.WaitForFrames(100)
	end)
end
return Spawner
)lua");
	fixture.CreateEntityWithScripts("Spawner", { fixture.GetAssets().FindScript("Assets/Scripts/Spawner.lua").value_or(0) });
	SetLines("Assets/Scripts/Spawner.lua", { 5 });
	bool checked = false;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
		const std::vector<LuaThreadInfo> threads = debugger.GetThreads();
		REQUIRE(threads.size() == 3);
		CHECK(threads[0].Id == 1);
		CHECK(threads[1].Id == stop.ThreadId);
		CHECK(threads[1].Name.find("Coroutine 1 of Spawner on 'Spawner'") != std::string::npos);
		Result<LuaStackTrace> trace = debugger.GetStackTrace(stop.ThreadId);
		REQUIRE(trace.IsOk());
		REQUIRE(trace->Frames.size() == 1);
		CHECK(trace->Frames[0].Line == 5);
		CHECK(trace->Frames[0].Entity == "Spawner");
		// The main thread is idle (the scheduler resumed the coroutine from the engine).
		Result<LuaStackTrace> main = debugger.GetStackTrace(1);
		REQUIRE(main.IsOk());
		CHECK(main->Frames.empty());
		CHECK(debugger.GetStackTrace(99).IsError());
		// A listed coroutine stopped by an evaluation and collected stays readable until the game continues.
		Result<LuaEvaluation> ended = debugger.Evaluate("self:StopCoroutine(self.waiter)");
		CHECK_MESSAGE(ended.IsOk(), (ended.IsOk() ? std::string() : ended.GetError()));
		lua_gc(fixture.GetSystem().GetLuaContext()->GetState(), LUA_GCCOLLECT);
		Result<LuaStackTrace> stopped = debugger.GetStackTrace(threads[2].Id);
		CHECK(stopped.IsOk());
		checked = true;
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(3);
	CHECK(checked);
}

TEST_CASE("LuaDebugger: variables, scopes, evaluation and assignment")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Inspect", R"lua(local Inspect = { Properties = { speed = 5.0 } }
local counter = 10
function Inspect:OnStart()
	local list = { 1, 2, 3, name = "x" }
	local position = Vec3(1, 2, 3)
	local hero = self.entity
	counter = counter + 1
	self.total = #list + counter
end
return Inspect
)lua");
	fixture.CreateEntityWithScripts("Hero", { fixture.GetAssets().FindScript("Assets/Scripts/Inspect.lua").value_or(0) });
	SetLines("Assets/Scripts/Inspect.lua", { 8 });
	bool checked = false;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
		const uint32_t frame = TopFrameId(debugger, stop);
		Result<LuaStackTrace> trace = debugger.GetStackTrace(stop.ThreadId);
		REQUIRE(trace.IsOk());
		CHECK(trace->Frames[0].Name == "Inspect:OnStart");

		const std::vector<LuaVariable> locals = ScopeVariables(debugger, "Locals", frame);
		const LuaVariable* list = FindVariable(locals, "list");
		const LuaVariable* position = FindVariable(locals, "position");
		const LuaVariable* hero = FindVariable(locals, "hero");
		const LuaVariable* self = FindVariable(locals, "self");
		REQUIRE(list);
		REQUIRE(position);
		REQUIRE(hero);
		REQUIRE(self);
		CHECK(list->Type == "table");
		CHECK(list->Value == "{1, 2, 3, name = \"x\"}");
		CHECK(list->IndexedVariables == 3);
		CHECK(list->NamedVariables == 1);
		CHECK(position->Type == "Vec3");
		CHECK(hero->Type == "Entity");
		CHECK(hero->Value.find("Hero") != std::string::npos);
		CHECK(self->Type == "Inspect");

		// Children: sorted integer keys, then names.
		Result<std::vector<LuaVariable>> listChildren = debugger.GetVariables(list->VariablesReference);
		REQUIRE(listChildren.IsOk());
		REQUIRE(listChildren->size() == 4);
		CHECK((*listChildren)[0].Name == "[1]");
		CHECK((*listChildren)[3].Name == "name");
		CHECK((*listChildren)[3].Value == "\"x\"");
		CHECK((*listChildren)[3].EvaluateName == "list.name");
		Result<std::vector<LuaVariable>> indexed = debugger.GetVariables(list->VariablesReference, LuaVariableFilter::Indexed, 1, 1);
		REQUIRE(indexed.IsOk());
		REQUIRE(indexed->size() == 1);
		CHECK((*indexed)[0].Name == "[2]");
		// Userdata show their properties through the bindings.
		Result<std::vector<LuaVariable>> positionChildren = debugger.GetVariables(position->VariablesReference);
		REQUIRE(positionChildren.IsOk());
		const LuaVariable* x = FindVariable(*positionChildren, "x");
		REQUIRE(x);
		CHECK(x->Value == "1.0");
		Result<std::vector<LuaVariable>> heroChildren = debugger.GetVariables(hero->VariablesReference);
		REQUIRE(heroChildren.IsOk());
		const LuaVariable* name = FindVariable(*heroChildren, "name");
		REQUIRE(name);
		CHECK(name->Value == "\"Hero\"");
		// The behaviour instance: its properties and its metatable.
		Result<std::vector<LuaVariable>> selfChildren = debugger.GetVariables(self->VariablesReference);
		REQUIRE(selfChildren.IsOk());
		CHECK(FindVariable(*selfChildren, "speed"));
		CHECK(FindVariable(*selfChildren, "[metatable]"));

		const std::vector<LuaVariable> upvalues = ScopeVariables(debugger, "Upvalues", frame);
		const LuaVariable* counter = FindVariable(upvalues, "counter");
		REQUIRE(counter);
		CHECK(counter->Value == "11");

		// Evaluation sees locals, upvalues and globals of the frame, and writes back.
		CHECK(Evaluate(debugger, "counter * 2") == "22");
		CHECK(Evaluate(debugger, "list.name .. self.speed") == "\"x5.0\"");
		CHECK(Evaluate(debugger, "position.y, #list") == "2.0, 3");
		CHECK(Evaluate(debugger, "counter = 100") == "");
		CHECK(Evaluate(debugger, "counter") == "100");
		CHECK(debugger.Evaluate("nope.field").IsError());
		CHECK(debugger.Evaluate("", frame).IsError());
		CHECK(debugger.Evaluate("1", 12345).IsError());

		// setVariable: a local, a table field, a userdata property.
		Result<std::vector<LuaScope>> scopes = debugger.GetScopes(frame);
		REQUIRE(scopes.IsOk());
		Result<LuaVariable> assigned = debugger.SetVariable((*scopes)[0].VariablesReference, "list", "{ 7, 8 }");
		REQUIRE(assigned.IsOk());
		CHECK(assigned->Value == "{7, 8}");
		Result<LuaVariable> field = debugger.SetVariable(list->VariablesReference, "name", "'y'");
		REQUIRE(field.IsOk());
		CHECK(field->Value == "\"y\"");
		Result<LuaVariable> property = debugger.SetVariable(position->VariablesReference, "x", "9");
		REQUIRE(property.IsOk());
		CHECK(Evaluate(debugger, "position.x") == "9.0");
		CHECK(debugger.SetVariable((*scopes)[0].VariablesReference, "missing", "1").IsError());
		CHECK(debugger.SetVariable(9999, "x", "1").IsError());
		CHECK(debugger.SetVariable(hero->VariablesReference, "isValid", "false").IsError());
		checked = true;
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	CHECK(checked);
	// The assignments reached the running code: #list (2) + counter (100 + 0).
	CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Inspect').total") == "102");
	// References belong to one stop.
	CHECK(LuaDebugger::Get().GetVariables(1).IsError());
}

TEST_CASE("LuaDebugger: varargs are listed and assigned by their bracketed index")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Varargs", R"lua(local Varargs = {}
local function Sum(...)
	local total = 0
	for _, value in ipairs({ ... }) do total = total + value end
	return total
end
function Varargs:OnStart()
	self.total = Sum(1, 2, 3)
end
return Varargs
)lua");
	fixture.CreateEntityWithScripts("Varargs", { fixture.GetAssets().FindScript("Assets/Scripts/Varargs.lua").value_or(0) });
	SetLines("Assets/Scripts/Varargs.lua", { 3 });
	std::vector<std::string> names;
	std::vector<bool> refused;
	bool assigned = false;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
		Result<LuaStackTrace> trace = debugger.GetStackTrace(stop.ThreadId);
		Result<std::vector<LuaScope>> scopes = trace && !trace->Frames.empty() ? debugger.GetScopes(trace->Frames[0].Id) : Result<std::vector<LuaScope>>(Error("no frame"));
		uint32_t varargs = 0;
		if (scopes)
		{
			for (const LuaScope& scope : *scopes)
				varargs = scope.Name == "Varargs" ? scope.VariablesReference : varargs;
		}
		if (Result<std::vector<LuaVariable>> listed = debugger.GetVariables(varargs))
		{
			for (const LuaVariable& variable : *listed)
				names.push_back(variable.Name);
		}
		assigned = debugger.SetVariable(varargs, "[2]", "20").IsOk();
		// Names that are not "[n]" with n >= 1 are errors, never parsed past their ends.
		for (std::string_view name : { "]", "[", "[]", "[0]", "[x]", "[2", "2]", "[2]x" })
			refused.push_back(debugger.SetVariable(varargs, name, "1").IsError());
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	CHECK(names == std::vector<std::string>{ "[1]", "[2]", "[3]" });
	CHECK(assigned);
	CHECK(refused == std::vector<bool>(8, true));
	CHECK(fixture.Run("return Scene.FindEntityByName('Varargs'):GetScript('Varargs').total") == "24");
}

TEST_CASE("LuaDebugger: evaluation never stops at breakpoints and has an instruction budget")
{
	ScriptSettings settings = ScriptingFixture::DefaultSettings();
	settings.InstructionBudget = 200'000;
	ScriptingFixture fixture(settings);
	TestDebugHost host;
	fixture.AddScript("Helper", R"lua(local Helper = {}
local function Twice(v)
	return v * 2
end
function Helper:OnStart()
	local value = 21
	self.value = value
end
Helper.Twice = Twice
return Helper
)lua");
	fixture.AddScript("Spinner", "local Spinner = {}\nfunction Spinner:OnCreate()\n\twhile true do end\nend\nreturn Spinner\n");
	fixture.CreateEntityWithScripts("Helper", { fixture.GetAssets().FindScript("Assets/Scripts/Helper.lua").value_or(0) });
	SetLines("Assets/Scripts/Helper.lua", { 3, 7 });
	bool checked = false;
	std::vector<std::vector<std::string>> pages;
	ScriptLogCapture log;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
		// Twice has a breakpoint on line 3: the evaluation runs through it.
		CHECK(Evaluate(debugger, "self.Twice(value)") == "42");
		Result<LuaEvaluation> endless = debugger.Evaluate("(function() while true do end end)()");
		REQUIRE(endless.IsError());
		CHECK(endless.GetError().find("instruction budget") != std::string::npos);
		// Waits cannot suspend an evaluation.
		Result<LuaEvaluation> wait = debugger.Evaluate("Coroutine.WaitForFrames(1)");
		REQUIRE(wait.IsError());
		CHECK(wait.GetError().find("inside a coroutine started with self:StartCoroutine") != std::string::npos);
		// Script code the engine runs for the evaluation (AddScript runs OnCreate at once, on the stopped
		// thread's state) has the budget too, although the stopped thread's hooks are off.
		static_cast<void>(debugger.Evaluate("self.entity:AddScript('Assets/Scripts/Spinner.lua')"));
		CHECK(log.Contains({ "Spinner:OnCreate", "exceeded its instruction budget" }));
		// An evaluation's environment kept past an error no longer reaches the frame.
		CHECK(debugger.Evaluate("self.kept = _ENV; error('stop here')").IsError());
		Result<LuaEvaluation> kept = debugger.Evaluate("self.kept.value");
		CHECK_MESSAGE(kept.IsError(), "the kept environment still reached the frame");
		if (kept.IsError())
			CHECK(kept.GetError().find("evaluation that has ended") != std::string::npos);
		// A page of a table: the sorted keys, then the metatable; only the page is described.
		Result<LuaEvaluation> big = debugger.Evaluate("setmetatable({ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }, {})");
		const uint32_t table = big.IsOk() ? big->VariablesReference : 0;
		auto names = [&](uint32_t start, uint32_t count) {
			std::vector<std::string> listed;
			if (Result<std::vector<LuaVariable>> page = debugger.GetVariables(table, LuaVariableFilter::All, start, count))
			{
				for (const LuaVariable& variable : *page)
					listed.push_back(variable.Name);
			}
			return listed;
		};
		pages = { names(8, 5), names(0, 2), names(40, 5) };
		checked = true;
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	CHECK(checked);
	const std::vector<std::vector<std::string>> expected = { { "[9]", "[10]", "[metatable]" }, { "[1]", "[2]" }, {} };
	CHECK(pages == expected);
	CHECK(host.GetStops().size() == 1);
}

TEST_CASE("LuaDebugger: breaks on uncaught errors, caught errors and coroutine errors")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Errors", R"lua(local Errors = {}
function Errors:OnStart()
	local ok = pcall(function() error("caught one") end)
	self.ok = ok
	self:StartCoroutine(function()
		Coroutine.WaitForFrames(1)
		local nothing = nil
		return nothing.field
	end)
	local value = nil
	local x = value.field
end
return Errors
)lua");
	fixture.CreateEntityWithScripts("Errors", { fixture.GetAssets().FindScript("Assets/Scripts/Errors.lua").value_or(0) });

	SUBCASE("uncaught only")
	{
		fixture.AddScript("Broken", "local Broken = {}\nfunction Broken:OnCreate()\n\terror('broken create')\nend\nreturn Broken\n");
		LuaDebugger::Get().SetExceptionFilters(LuaExceptionFilters{ true, false });
		std::string valueAtStop;
		host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
			if (stop.Line == 11)
			{
				valueAtStop = Evaluate(debugger, "tostring(value)");
				// Script code the evaluation runs fails with its own error, which must not replace this one.
				static_cast<void>(debugger.Evaluate("self.entity:AddScript('Assets/Scripts/Broken.lua')"));
			}
			static_cast<void>(debugger.Continue());
		});
		ScriptLogCapture log;
		fixture.Step(3);
		REQUIRE(host.GetStops().size() == 1);
		const LuaStopInfo& stop = host.GetStops()[0];
		CHECK(stop.Reason == LuaStopReason::Exception);
		CHECK(stop.Line == 11);
		CHECK(stop.ExceptionText.find("attempt to index a nil value") != std::string::npos);
		CHECK(valueAtStop == "\"nil\"");
		// The error then faults the behaviour as usual (its coroutine stops with it), with its traceback.
		CHECK(log.Contains({ "Errors:OnStart", "attempt to index a nil value", "stack traceback" }));
		CHECK(log.Contains({ "Broken:OnCreate", "broken create" }));
	}

	SUBCASE("all errors: caught ones at the throw point (pcall still returns false), then uncaught ones")
	{
		LuaDebugger::Get().SetExceptionFilters(LuaExceptionFilters{ false, true });
		host.SetHandler([](LuaDebugger& debugger, const LuaStopInfo&) { static_cast<void>(debugger.Continue()); });
		fixture.Step(1);
		REQUIRE(host.GetStops().size() == 2);
		CHECK(host.GetStops()[0].Line == 3);
		CHECK(host.GetStops()[0].ExceptionText.find("caught one") != std::string::npos);
		CHECK(host.GetStops()[1].Line == 11);
		CHECK(fixture.Run("return Scene.FindEntityByName('Errors'):GetScript('Errors').ok") == "false");
	}
}

TEST_CASE("LuaDebugger: breaks where an engine coroutine dies with an error")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Dying", R"lua(local Dying = {}
function Dying:OnStart()
	self:StartCoroutine(function()
		Coroutine.WaitForFrames(1)
		local nothing = nil
		return nothing.field
	end)
end
return Dying
)lua");
	fixture.CreateEntityWithScripts("Dying", { fixture.GetAssets().FindScript("Assets/Scripts/Dying.lua").value_or(0) });
	LuaDebugger::Get().SetExceptionFilters(LuaExceptionFilters{ true, false });
	uint32_t thread = 0;
	std::string nothing;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
		thread = stop.ThreadId;
		nothing = Evaluate(debugger, "nothing");
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(3);
	REQUIRE(host.GetStops().size() == 1);
	CHECK(host.GetStops()[0].Line == 6);
	CHECK(host.GetStops()[0].Reason == LuaStopReason::Exception);
	CHECK(nothing == "nil");
	CHECK(thread != 1);
}

TEST_CASE("LuaDebugger: Debug.Break stops at the caller")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Breaker", "local Breaker = {}\nfunction Breaker:OnStart()\n\tlocal here = 5\n\tDebug.Break()\n\tself.after = here\nend\nreturn Breaker\n");
	fixture.CreateEntityWithScripts("Breaker", { fixture.GetAssets().FindScript("Assets/Scripts/Breaker.lua").value_or(0) });
	std::string here;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
		here = Evaluate(debugger, "here");
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	REQUIRE(host.GetStops().size() == 1);
	CHECK(host.GetStops()[0].Reason == LuaStopReason::Break);
	CHECK(host.GetStops()[0].Line == 4);
	CHECK(here == "5");
	CHECK(fixture.Run("return Scene.FindEntityByName('Breaker'):GetScript('Breaker').after") == "5");
}

TEST_CASE("LuaDebugger: pause stops at the next line any script runs")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Ticker", "local Ticker = {}\nfunction Ticker:OnUpdate(dt)\n\tself.ticks = (self.ticks or 0) + 1\nend\nreturn Ticker\n");
	fixture.CreateEntityWithScripts("Ticker", { fixture.GetAssets().FindScript("Assets/Scripts/Ticker.lua").value_or(0) });
	fixture.Step(1);
	REQUIRE(LuaDebugger::Get().Pause().IsOk());
	CHECK(LuaDebugger::Get().IsPauseRequested());
	fixture.Step(1);
	REQUIRE(host.GetStops().size() == 1);
	CHECK(host.GetStops()[0].Reason == LuaStopReason::Pause);
	CHECK(host.GetStops()[0].Line == 3);
	CHECK_FALSE(LuaDebugger::Get().IsPauseRequested());
	// Continue while running cancels a pending pause; there is nothing else to continue.
	REQUIRE(LuaDebugger::Get().Pause().IsOk());
	CHECK(LuaDebugger::Get().Continue().IsOk());
	CHECK(LuaDebugger::Get().Continue().IsError());
}

TEST_CASE("LuaDebugger: a game that cannot stop skips the stop and says why")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	host.SetBlocker(std::string("nobody could continue it"));
	const AssetHandle script = fixture.AddScript("Stepper", StepperSource);
	fixture.CreateEntityWithScripts("Hero", { script });
	SetLines("Assets/Scripts/Stepper.lua", { 10 });
	ScriptLogCapture log;
	fixture.Step(1);
	CHECK(host.GetStops().empty());
	CHECK(log.Contains({ "did not stop at Assets/Scripts/Stepper.lua:10", "nobody could continue it" }));
	CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Stepper').result") == "4");
}

TEST_CASE("LuaDebugger: stopping play while stopped runs no more script code")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Abort", R"lua(local Abort = {}
function Abort:OnUpdate(dt)
	local entity = self.entity
	Debug.Log("before " .. entity.name)
	entity.name = "renamed"
	Debug.Log("after " .. entity.name)
	pcall(function() Debug.Log("caught " .. entity.name) end)
end
function Abort:OnDestroy()
	Debug.Log("destroyed " .. self.entity.name)
end
return Abort
)lua");
	const AssetHandle script = fixture.GetAssets().FindScript("Assets/Scripts/Abort.lua").value_or(0);
	fixture.CreateEntityWithScripts("First", { script });
	fixture.CreateEntityWithScripts("Second", { script });
	fixture.Start();
	// Line 5 is one instruction (a field set on a local, calling the entity's C __newindex): not even it runs.
	SetLines("Assets/Scripts/Abort.lua", { 5 });
	host.SetHandler([](LuaDebugger& debugger, const LuaStopInfo&) { debugger.RequestAbort(); });
	const uint64_t faults = ScriptEngine::GetFaultCount();
	ScriptLogCapture log;
	fixture.Step(1);
	REQUIRE(host.GetStops().size() == 1);
	CHECK(log.Contains({ "before First" }));
	CHECK(static_cast<bool>(fixture.GetScene().FindEntityByName("First")));
	CHECK_FALSE(static_cast<bool>(fixture.GetScene().FindEntityByName("renamed")));
	CHECK_FALSE(log.Contains({ "after" }));
	CHECK_FALSE(log.Contains({ "caught" }));
	// The second behaviour's update is refused, not faulted.
	CHECK_FALSE(log.Contains({ "before Second" }));
	CHECK(LuaDebugger::Get().IsAborting());
	fixture.GetScene().OnRuntimeStop();
	CHECK_FALSE(log.Contains({ "destroyed" }));
	CHECK(ScriptEngine::GetFaultCount() == faults);
	CHECK(log.Count("faulted") == 0);
	LuaDebugger::Get().EndAbort();
	CHECK_FALSE(LuaDebugger::Get().IsAborting());
}

TEST_CASE("LuaDebugger: breakpoints in OnStart, OnDestroy, a contact callback, a message handler and a UI event")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Events", R"lua(local Events = {}
function Events:OnStart()
	self.started = true
end
function Events:OnCollisionEnter(collision)
	self.hit = collision.entity
end
function Events:Ping(value)
	self.pinged = value
end
function Events:OnClick()
	self.clicked = true
end
function Events:OnDestroy()
	Events.destroyed = true
end
return Events
)lua");
	Entity entity = fixture.CreateEntityWithScripts("Target", { fixture.GetAssets().FindScript("Assets/Scripts/Events.lua").value_or(0) });
	Entity other = fixture.GetScene().CreateEntity("Other");
	SetLines("Assets/Scripts/Events.lua", { 3, 6, 9, 12, 15 });
	std::vector<std::string> evaluated;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo& stop) {
		if (stop.Line == 6)
			evaluated.push_back(Evaluate(debugger, "collision.entity.name"));
		if (stop.Line == 9)
			evaluated.push_back(Evaluate(debugger, "value"));
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	ScriptCollision collision;
	collision.Self = entity.GetHandle();
	collision.Other = other.GetHandle();
	fixture.GetSystem().DispatchCollision(collision);
	// A Lua call made by native code in the middle of a script (SendMessage).
	fixture.Run("Scene.FindEntityByName('Target'):SendMessage('Ping', 7)");
	// A UI event, delivered by the UI system's dispatch.
	ScriptUIBridge* ui = fixture.GetSystem().GetUIBridge();
	REQUIRE(ui);
	UIEvent click;
	click.Type = UIEventType::Click;
	click.Entity = entity.GetHandle();
	click.EntityID = entity.GetUUID();
	ui->OnUIEvent(click);
	fixture.GetScene().OnRuntimeStop();
	CHECK(host.GetStopLines() == std::vector<int>{ 3, 6, 9, 12, 15 });
	CHECK(evaluated == std::vector<std::string>{ "\"Other\"", "7" });
}

TEST_CASE("LuaDebugger: while stopped the game is frozen and the running text is kept")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	const AssetHandle script = fixture.AddScript("Frozen", R"lua(local Frozen = { Properties = { speed = 3.0 } }
function Frozen:OnStart()
	self.started = true
end
function Frozen:OnCollisionEnter(collision)
	Debug.Log("collided")
end
return Frozen
)lua");
	Entity entity = fixture.CreateEntityWithScripts("Frozen", { script });
	SetLines("Assets/Scripts/Frozen.lua", { 3 });
	bool checked = false;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
		ScriptSystem& system = fixture.GetSystem();
		// Engine calls into scripts are refused (not faulted) while the game is stopped.
		ScriptLogCapture log;
		ScriptCollision collision;
		collision.Self = entity.GetHandle();
		collision.Other = entity.GetHandle();
		system.DispatchCollision(collision);
		CHECK_FALSE(log.Contains({ "collided" }));
		CHECK(log.Contains({ "refused because the game is stopped" }));
		// The Inspector's reads still work.
		const std::optional<Value> speed = system.GetInstanceProperty(entity, 0, "speed");
		REQUIRE(speed);
		CHECK(speed->GetFloat() == doctest::Approx(3.0));
		// A change to the file does not touch the running state; the debugger keeps the running text.
		fixture.GetAssets().SetScript(script, "Assets/Scripts/Frozen.lua", "-- changed\nreturn {}\n");
		Result<LuaSourceText> source = debugger.GetSource("Assets/Scripts/Frozen.lua");
		REQUIRE(source.IsOk());
		CHECK(source->Running);
		CHECK(source->Text.find("Frozen:OnStart") != std::string::npos);
		checked = true;
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	CHECK(checked);
	CHECK(fixture.Run("return Scene.FindEntityByName('Frozen'):GetScript('Frozen').started") == "true");
}

TEST_CASE("LuaDebugger: the instruction budget still stops endless loops while breakpoints are set")
{
	ScriptSettings settings = ScriptingFixture::DefaultSettings();
	settings.InstructionBudget = 100'000;
	ScriptingFixture fixture(settings);
	TestDebugHost host;
	fixture.AddScript("Endless", "local Endless = {}\nfunction Endless:OnStart()\n\tlocal i = 0\n\twhile true do i = i + 1 end\nend\nreturn Endless\n");
	fixture.AddScript("Other", "local Other = {}\nfunction Other:OnStart()\n\tself.x = 1\nend\nreturn Other\n");
	fixture.CreateEntityWithScripts("Endless", { fixture.GetAssets().FindScript("Assets/Scripts/Endless.lua").value_or(0) });
	SetLines("Assets/Scripts/Other.lua", { 3 });
	ScriptLogCapture log;
	fixture.Step(1);
	CHECK(log.Contains({ "Endless:OnStart", "exceeded its instruction budget" }));
	CHECK((ThreadHookMask(fixture.GetSystem().GetLuaContext()->GetState()) & LUA_MASKLINE) != 0);
}

TEST_CASE("LuaDebugger: no line hook runs without a session or without breakpoints")
{
	ScriptingFixture fixture;
	fixture.AddScript("Sleeper", "local Sleeper = {}\nfunction Sleeper:OnStart()\n\tself:StartCoroutine(function() Coroutine.WaitForFrames(1000) end)\nend\nreturn Sleeper\n");
	fixture.CreateEntityWithScripts("Sleeper", { fixture.GetAssets().FindScript("Assets/Scripts/Sleeper.lua").value_or(0) });
	fixture.Step(1);
	LuaContext& context = *fixture.GetSystem().GetLuaContext();
	const std::vector<LuaCoroutineScheduler::CoroutineInfo> coroutines = fixture.GetSystem().GetCoroutines().GetCoroutines();
	REQUIRE(coroutines.size() == 1);
	lua_State* main = context.GetState();
	lua_State* coroutine = coroutines[0].Thread;
	auto everyThread = [&](int expected) {
		bool all = true;
		LuaInternals::ForEachThread(main, [&](lua_State* thread) { all = all && ThreadHookMask(thread) == expected; });
		return all;
	};
	CHECK(ThreadHookMask(main) == LUA_MASKCOUNT);
	CHECK(ThreadHookMask(coroutine) == LUA_MASKCOUNT);
	CHECK(everyThread(LUA_MASKCOUNT));
	{
		TestDebugHost host;
		// A session alone changes nothing.
		CHECK(everyThread(LUA_MASKCOUNT));
		SetLines("Assets/Scripts/Sleeper.lua", { 3 });
		// Every thread gets the line event, also the coroutine that was suspended before.
		CHECK(everyThread(LUA_MASKCOUNT | LUA_MASKLINE));
		REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Sleeper.lua", {}).IsOk());
		CHECK(everyThread(LUA_MASKCOUNT));
		SetLines("Assets/Scripts/Sleeper.lua", { 3 });
		CHECK(everyThread(LUA_MASKCOUNT | LUA_MASKLINE));
	}
	// The session ended: breakpoints are gone, and so are the line events.
	CHECK(everyThread(LUA_MASKCOUNT));
	CHECK(LuaDebugger::Get().GetBreakpoints().empty());
}

TEST_CASE("LuaDebugger: code lines of a script")
{
	Result<std::vector<int>> lines = LuaInternals::CollectCodeLines(StepperSource, "Stepper.lua");
	REQUIRE(lines.IsOk());
	// A local function's header line has no code (its closure is made at its "end"); a method
	// definition's line has (the assignment), and so does every "end" (the implicit return).
	CHECK(*lines == std::vector<int>{ 1, 3, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15 });
	Result<std::vector<int>> gaps = LuaInternals::CollectCodeLines("\xEF\xBB\xBFlocal a = 1\n\n-- comment\nlocal b = 2\n", "Gaps.lua");
	REQUIRE(gaps.IsOk());
	CHECK(*gaps == std::vector<int>{ 1, 4 });
	CHECK(LuaInternals::CollectCodeLines("local = 1", "Bad.lua").IsError());
}

TEST_CASE("LuaDebugger: pcall and xpcall answer like Lua's own, breaking on caught errors or not")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.Start();
	// Each record: how many values the call returned, then the values. The expected text is what Lua's
	// own pcall and xpcall (lbaselib.c) return, also across a yield inside the protected call.
	constexpr std::string_view Probe = R"lua(
local results = {}
local function record(...)
	local parts = { tostring(select('#', ...)) }
	for i = 1, select('#', ...) do parts[#parts + 1] = tostring((select(i, ...))) end
	results[#results + 1] = table.concat(parts, ',')
end
local function handler(m) return 'handled ' .. tostring(m) end
record(pcall(function() end))
record(pcall(function() return 'a' end))
record(pcall(function() return 'a', 'b', 'c' end))
record(pcall(function(x, y) return y, x end, 1, 2))
record(pcall(error, 'boom'))
record(xpcall(function() end, handler))
record(xpcall(function() return 'x', 'y' end, handler))
record(xpcall(error, handler, 'boom'))
local waiting = coroutine.wrap(function()
	record(pcall(function() coroutine.yield(); return 'after', 'yield' end))
	record(xpcall(function() coroutine.yield(); return 'x' end, handler))
	record(pcall(function() coroutine.yield() end))
end)
waiting()
waiting()
waiting()
waiting()
return table.concat(results, ';')
)lua";
	const std::string expected = "1,true;2,true,a;4,true,a,b,c;3,true,2,1;2,false,boom;1,true;3,true,x,y;2,false,handled boom;3,true,after,yield;2,true,x;1,true";
	host.SetHandler([](LuaDebugger& debugger, const LuaStopInfo&) { static_cast<void>(debugger.Continue()); });
	LuaDebugger::Get().SetExceptionFilters(LuaExceptionFilters{ false, false });
	CHECK(fixture.Run(Probe) == expected);
	CHECK(host.GetStops().empty());
	LuaDebugger::Get().SetExceptionFilters(LuaExceptionFilters{ false, true });
	CHECK(fixture.Run(Probe) == expected);
	// With the filter on, the two caught errors stopped where they were raised.
	CHECK(host.GetStops().size() == 2);
}

TEST_CASE("LuaDebugger: evaluation results of any number and size are described")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Holder", R"lua(local Holder = {}
function Holder:OnStart()
	local list = {}
	for i = 1, 300 do list[i] = i end
	self.list = list
end
return Holder
)lua");
	fixture.CreateEntityWithScripts("Holder", { fixture.GetAssets().FindScript("Assets/Scripts/Holder.lua").value_or(0) });
	SetLines("Assets/Scripts/Holder.lua", { 5 });
	std::vector<std::string> errors;
	uint32_t many = 0;
	std::string manyValue;
	uint32_t unpacked = 0;
	size_t listed = 0;
	host.SetHandler([&](LuaDebugger& debugger, const LuaStopInfo&) {
		// lua_call leaves no free stack slot above many results: describing them must make room first.
		if (Result<LuaEvaluation> result = debugger.Evaluate("1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, { speed = 5 }"))
		{
			many = result->ResultCount;
			manyValue = result->Value;
		}
		else
			errors.push_back(result.GetError());
		if (Result<LuaEvaluation> result = debugger.Evaluate("table.unpack(list)"))
			unpacked = result->ResultCount;
		else
			errors.push_back(result.GetError());
		if (Result<LuaEvaluation> result = debugger.Evaluate("list"))
		{
			if (Result<std::vector<LuaVariable>> children = debugger.GetVariables(result->VariablesReference, LuaVariableFilter::All, 0, 1000))
				listed = children->size();
		}
		static_cast<void>(debugger.Continue());
	});
	fixture.Step(1);
	CHECK(errors.empty());
	CHECK(many == 18);
	CHECK(manyValue.find("speed = 5") != std::string::npos);
	CHECK(unpacked == 300);
	CHECK(listed == 300);
}

TEST_CASE("LuaDebugger: a script's breakpoints set again keep their ids and hits, and other clients hear of changes")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	OutputRecorder other;
	fixture.AddScript("Ticker", R"lua(local Ticker = {}
function Ticker:OnUpdate(dt)
	self.a = (self.a or 0) + 1
	self.b = (self.b or 0) + 1
	self.c = (self.c or 0) + 1
end
return Ticker
)lua");
	fixture.CreateEntityWithScripts("Ticker", { fixture.GetAssets().FindScript("Assets/Scripts/Ticker.lua").value_or(0) });
	host.SetHandler([](LuaDebugger& debugger, const LuaStopInfo&) { static_cast<void>(debugger.Continue()); });
	const std::vector<LuaBreakpoint> first = SetLines("Assets/Scripts/Ticker.lua", { 3, 4 });
	REQUIRE(first.size() == 2);
	fixture.Step(2);
	CHECK(host.GetStops().size() == 4);
	other.Added.clear();
	other.Removed.clear();

	// A client sends the script's whole list: line 3 unchanged, line 4 dropped, line 5 new.
	const std::vector<LuaBreakpointRequest> again = { LuaBreakpointRequest{ 3 }, LuaBreakpointRequest{ 5 } };
	Result<std::vector<LuaBreakpoint>> second = LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Ticker.lua", again);
	REQUIRE(second.IsOk());
	REQUIRE(second->size() == 2);
	CHECK((*second)[0].Id == first[0].Id);
	CHECK((*second)[0].Hits == 2);
	CHECK((*second)[1].Id != first[1].Id);
	CHECK((*second)[1].Hits == 0);
	REQUIRE(other.Added.size() == 1);
	CHECK(other.Added[0].Line == 5);
	REQUIRE(other.Removed.size() == 1);
	CHECK(other.Removed[0].Id == first[1].Id);

	// The client that set them hears nothing (it has the answer); a changed condition is a new breakpoint.
	other.Added.clear();
	other.Removed.clear();
	std::vector<LuaBreakpointRequest> own = again;
	own[1].Condition = "self.c > 1";
	Result<std::vector<LuaBreakpoint>> third = LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Ticker.lua", own, &other);
	REQUIRE(third.IsOk());
	CHECK((*third)[0].Id == first[0].Id);
	CHECK((*third)[1].Id != (*second)[1].Id);
	CHECK(other.Added.empty());
	CHECK(other.Removed.empty());
}

// Not part of the test run (it measures time and checks nothing): Melaphyre-Tests --no-skip
// --test-case="LuaDebugger: cost*" prints milliseconds per frame (Docs/Design/LuaDebugger.md §11).
TEST_CASE("LuaDebugger: cost of the debugger on a script-heavy scene" * doctest::skip())
{
	constexpr int Entities = 200;
	constexpr int Frames = 300;
	auto measure = [&](const char* label, const std::function<void(ScriptingFixture&)>& prepare) {
		ScriptingFixture fixture;
		const AssetHandle script = fixture.AddScript("Busy", R"lua(local Busy = {}
function Busy:OnUpdate(dt)
	local sum = 0
	for i = 1, 50 do
		sum = sum + math.sin(i * dt) * i
	end
	self.sum = sum
end
return Busy
)lua");
		fixture.AddScript("Other", "local Other = {}\nfunction Other:OnUpdate(dt)\n\tself.x = dt\nend\nreturn Other\n");
		for (int i = 0; i < Entities; i++)
			fixture.CreateEntityWithScripts(fmt::format("Busy {}", i), { script });
		fixture.Step(10);
		prepare(fixture);
		const auto start = std::chrono::steady_clock::now();
		fixture.Step(Frames);
		const double milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		const std::string text = fmt::format("{}: {:.3f} ms per frame ({} behaviours, a 50-iteration loop each)", label, milliseconds / Frames, Entities);
		MESSAGE(text);
	};
	measure("no debugger session", [](ScriptingFixture&) {});
	{
		TestDebugHost host;
		measure("session, no breakpoints", [](ScriptingFixture&) {});
		measure("breakpoint in another script", [](ScriptingFixture&) { SetLines("Assets/Scripts/Other.lua", { 3 }); });
		measure("breakpoint in the same script, on a line no frame runs", [](ScriptingFixture&) { SetLines("Assets/Scripts/Busy.lua", { 9 }); });
	}
}
