#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Editor/EditorDebugger.h"
#include "Panels/DebuggerPanel.h"
#include "Panels/Models/DebuggerModel.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <imgui.h>

// The Debugger window through the headless UI harness (Docs/Design/LuaDebugger.md §7.3): the stop loop
// runs harness frames nested inside the stopped script, like the windowed editor's nested frames.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr std::string_view StepperScript = R"lua(local Stepper = {}
function Stepper:OnUpdate(dt)
	local a = 1
	local b = a + 1
	self.total = (self.total or 0) + b
end
return Stepper
)lua";

	ImVec2 MidPoint(const std::pair<ImVec2, ImVec2>& rect)
	{
		return ImVec2((rect.first.x + rect.second.x) * 0.5f, (rect.first.y + rect.second.y) * 0.5f);
	}

}

TEST_CASE("Debugger panel: breakpoints from the gutter, a stop shown with its stack, stepping and continuing from the UI")
{
	EditorFixture fixture;
	fixture.WriteAsset("Assets/Scripts/Stepper.lua", StepperScript);
	fixture.CreateEntity(Json{ { "name", "Stepper" } });
	fixture.Call("lua.attach", Json{ { "entities", Json::array({ "Stepper" }) }, { "script", "Assets/Scripts/Stepper.lua" } });
	EditorUiHarness harness(fixture);
	EditorUI& ui = harness.GetUI();
	DebuggerPanel* panel = ui.GetDebugger();
	REQUIRE(panel);
	ui.ShowWindow("Debugger");
	harness.Frame(3);

	// A double-click elsewhere (here: the call it makes) shows a script; its gutter toggles breakpoints.
	ui.ShowInDebugger("Assets/Scripts/Stepper.lua", 1);
	harness.Frame(2);
	REQUIRE(panel->GetSource());
	CHECK(panel->GetSource()->Path == "Assets/Scripts/Stepper.lua");
	std::optional<std::pair<ImVec2, ImVec2>> gutter = panel->GetGutterRect(3);
	REQUIRE(gutter);
	harness.Click(MidPoint(*gutter));
	harness.Frame(2);
	std::vector<LuaBreakpoint> breakpoints = LuaDebugger::Get().GetBreakpoints();
	REQUIRE(breakpoints.size() == 1);
	CHECK(breakpoints[0].Line == 3);
	CHECK(breakpoints[0].Verified);
	panel->GetModel().AddWatch("a + 100");

	// The stop loop: harness frames nested in the stopped script, scripted per stop.
	std::vector<int> stopLines;
	std::vector<std::string> watchValues;
	uint64_t currentStop = 0;
	int framesInStop = 0;
	bool swept = false;
	EditorDebugger::StopLoop loop;
	loop.Pump = [&] {
		const LuaStopInfo* stop = LuaDebugger::Get().GetStop();
		REQUIRE(stop);
		if (stop->StopId != currentStop)
		{
			currentStop = stop->StopId;
			framesInStop = 0;
			stopLines.push_back(stop->Line);
		}
		harness.Frame(1);
		framesInStop++;
		if (framesInStop == 3)
		{
			// The stop is shown: its script at its line, the frame, the watch.
			CHECK(panel->GetModel().GetScript() == "Assets/Scripts/Stepper.lua");
			CHECK(panel->GetModel().GetFocusLine() == stop->Line);
			CHECK(panel->GetModel().GetSelectedFrame() != 0);
			REQUIRE(panel->GetModel().GetWatches().size() == 1);
			watchValues.push_back(panel->GetModel().GetWatches()[0].Value);
			if (!swept)
			{
				// Every item of the panel (and the rest of the editor) drawn while stopped, without ID conflicts.
				swept = true;
				harness.SweepMouse();
			}
			if (stopLines.size() == 1)
				harness.PressKey(ImGuiKey_F10); // Step Over
			else
			{
				std::optional<std::pair<ImVec2, ImVec2>> button = panel->GetButtonRect("continue");
				REQUIRE(button);
				harness.Click(MidPoint(*button));
			}
		}
		if (framesInStop > 60)
		{
			FAIL_CHECK("the UI did not continue the game");
			static_cast<void>(LuaDebugger::Get().Continue());
		}
	};
	fixture.GetEditor().GetDebugger().SetStopLoop(std::move(loop));
	fixture.Call("play.start", Json{ { "paused", true } });
	fixture.Call("play.step", Json{ { "frames", 1 } });
	fixture.GetEditor().GetDebugger().SetStopLoop({});

	// Stopped at the breakpoint (line 3), stepped over to line 4, continued.
	CHECK(stopLines == std::vector<int>{ 3, 4 });
	// The watch was evaluated at each stop: `a` is not yet assigned on line 3.
	REQUIRE(watchValues.size() == 2);
	CHECK(watchValues[1] == "101");
	CHECK_FALSE(LuaDebugger::Get().IsStopped());
	harness.Frame(2);
	fixture.Call("play.stop");
}

TEST_CASE("Debugger model: gutter toggles keep the other breakpoints, watches refuse duplicates")
{
	std::vector<LuaBreakpoint> breakpoints(3);
	breakpoints[0].Id = 1;
	breakpoints[0].Path = "Assets/Scripts/A.lua";
	breakpoints[0].RequestedLine = 2;
	breakpoints[0].Line = 3;
	breakpoints[0].Condition = "x > 1";
	breakpoints[1].Id = 2;
	breakpoints[1].Path = "Assets/Scripts/A.lua";
	breakpoints[1].RequestedLine = 8;
	breakpoints[1].Line = 8;
	breakpoints[1].LogMessage = "hi {x}";
	breakpoints[2].Id = 3;
	breakpoints[2].Path = "Assets/Scripts/B.lua";
	breakpoints[2].RequestedLine = 1;
	breakpoints[2].Line = 1;

	// Clicking the line a breakpoint bound to removes it; the other keeps its log message.
	Json removed = DebuggerModel::ToggleBreakpoint(breakpoints, "Assets/Scripts/A.lua", 3);
	REQUIRE(removed["breakpoints"].size() == 1);
	CHECK(removed["breakpoints"][0]["line"] == 8);
	CHECK(removed["breakpoints"][0]["logMessage"] == "hi {x}");
	// A new line adds one; the condition of the existing one stays.
	Json added = DebuggerModel::ToggleBreakpoint(breakpoints, "Assets/Scripts/A.lua", 5);
	REQUIRE(added["breakpoints"].size() == 3);
	CHECK(added["breakpoints"][0]["condition"] == "x > 1");
	CHECK(added["breakpoints"][2]["line"] == 5);
	Json removeB = DebuggerModel::RemoveBreakpoint(breakpoints, 3);
	CHECK(removeB["script"] == "Assets/Scripts/B.lua");
	CHECK(removeB["breakpoints"].empty());
	CHECK(DebuggerModel::RemoveBreakpoint(breakpoints, 99).is_null());

	DebuggerModel model;
	CHECK(model.AddWatch("  self.speed "));
	CHECK_FALSE(model.AddWatch("self.speed"));
	CHECK_FALSE(model.AddWatch("   "));
	CHECK(model.GetWatches()[0].Expression == "self.speed");
	model.RemoveWatch(0);
	CHECK(model.GetWatches().empty());

	CHECK_FALSE(model.TrackStop(0));
	CHECK(model.TrackStop(4));
	CHECK_FALSE(model.TrackStop(4));
	model.OpenScript("Assets/Scripts/A.lua", 12);
	CHECK(model.ConsumeScrollRequest());
	CHECK_FALSE(model.ConsumeScrollRequest());
	CHECK(model.GetSelectedLine() == 12);
}
