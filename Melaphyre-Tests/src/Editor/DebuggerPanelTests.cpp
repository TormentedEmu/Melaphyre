#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Editor/EditorDebugger.h"
#include "Panels/DebuggerPanel.h"
#include "Panels/Models/DebuggerModel.h"
#include "UI/Widgets.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <imgui.h>
#include <spdlog/fmt/fmt.h>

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

	bool LoggedSince(uint64_t since, std::string_view text)
	{
		for (const LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(since))
		{
			if (entry.Message.find(text) != std::string::npos)
				return true;
		}
		return false;
	}

	void SetUpScript(EditorFixture& fixture, std::string_view name, std::string_view source)
	{
		const std::string path = fmt::format("Assets/Scripts/{}.lua", name);
		fixture.WriteAsset(path, source);
		fixture.CreateEntity(Json{ { "name", std::string(name) } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ std::string(name) }) }, { "script", path } });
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

TEST_CASE("Debugger panel: the toolbar's Play, Pause and Step run between frames, where breakpoints stop")
{
	EditorFixture fixture;
	SetUpScript(fixture, "Starter", "local Starter = {}\nfunction Starter:OnCreate()\n\tself.created = true\nend\nfunction Starter:OnStart()\n\tself.started = true\nend\nreturn Starter\n");
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Starter.lua" }, { "breakpoints", Json::array({ Json{ { "line", 3 } }, Json{ { "line", 6 } } }) } });
	EditorUiHarness harness(fixture);
	EditorUI& ui = harness.GetUI();
	harness.Frame(3);

	std::vector<int> lines;
	EditorDebugger::StopLoop loop;
	// Like the editor layer: the game cannot stop while the UI frame is being drawn.
	loop.Blocker = [&]() -> std::optional<std::string> {
		if (harness.IsDrawing())
			return std::string("the editor is drawing its windows");
		return std::nullopt;
	};
	loop.Pump = [&] {
		lines.push_back(LuaDebugger::Get().GetStop()->Line);
		static_cast<void>(LuaDebugger::Get().Continue());
	};
	fixture.GetEditor().GetDebugger().SetStopLoop(std::move(loop));
	auto click = [&](std::string_view id) {
		std::optional<std::pair<ImVec2, ImVec2>> button = ui.GetToolbarButtonRect(id);
		REQUIRE(button);
		harness.Click(MidPoint(*button));
		harness.Frame(1);
	};

	// Play: OnCreate runs as play starts. Then Pause, and Step runs the first frame: OnStart.
	click("play");
	CHECK(fixture.GetEditor().IsPlaying());
	click("pause");
	CHECK(fixture.GetEditor().IsPaused());
	click("step");
	fixture.GetEditor().GetDebugger().SetStopLoop({});
	CHECK(lines == std::vector<int>{ 3, 6 });
	click("play");
	CHECK_FALSE(fixture.GetEditor().IsPlaying());
}

TEST_CASE("Debugger panel: closing the window stops play between frames, and quits in one go while stopped")
{
	EditorFixture fixture;
	SetUpScript(fixture, "Closer", "local Closer = {}\nfunction Closer:OnUpdate(dt)\n\tDebug.Log('updating')\nend\nfunction Closer:OnDestroy()\n\tDebug.Log('destroyed')\nend\nreturn Closer\n");
	fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Closer.scene" } });
	EditorUiHarness harness(fixture);
	EditorUI& ui = harness.GetUI();
	harness.Frame(2);

	// Playing: the close request (from the window's close callback) runs no script itself.
	fixture.Call("play.start", Json{ { "paused", true } });
	uint64_t since = Log::GetBuffer()->GetLatestSequence();
	ui.RequestQuit();
	CHECK(fixture.GetEditor().IsPlaying());
	CHECK_FALSE(LoggedSince(since, "destroyed"));
	harness.Frame(3);
	CHECK_FALSE(fixture.GetEditor().IsPlaying());
	CHECK(LoggedSince(since, "destroyed"));
	CHECK(harness.m_CloseRequested);

	// Stopped in the debugger: one close ends the stopped scripts, then play, then the editor.
	harness.m_CloseRequested = false;
	fixture.Call("debug.setBreakpoints", Json{ { "script", "Assets/Scripts/Closer.lua" }, { "breakpoints", Json::array({ Json{ { "line", 3 } } }) } });
	fixture.Call("play.start", Json{ { "paused", true } });
	since = Log::GetBuffer()->GetLatestSequence();
	int frames = 0;
	EditorDebugger::StopLoop loop;
	loop.Pump = [&] {
		if (frames++ == 0)
			ui.RequestQuit();
		harness.Frame(1);
		if (frames > 60)
		{
			FAIL_CHECK("the close request did not end the stopped game");
			static_cast<void>(LuaDebugger::Get().Continue());
		}
	};
	fixture.GetEditor().GetDebugger().SetStopLoop(std::move(loop));
	fixture.Call("play.step", Json{ { "frames", 1 } });
	fixture.GetEditor().GetDebugger().SetStopLoop({});
	CHECK_FALSE(fixture.GetEditor().IsPlaying());
	harness.Frame(2);
	CHECK(harness.m_CloseRequested);
	CHECK_FALSE(LoggedSince(since, "updating"));
	CHECK_FALSE(LoggedSince(since, "destroyed"));
}

TEST_CASE("Debugger panel: console locations open Lua in the Debugger and other files in the script editor")
{
	EditorFixture fixture;
	fixture.WriteAsset("Assets/Scripts/Stepper.lua", StepperScript);
	EditorUiHarness harness(fixture);
	EditorUI& ui = harness.GetUI();
	ui.GetPreferences().ScriptEditorCommand.clear();
	harness.Frame(2);
	DebuggerPanel* panel = ui.GetDebugger();
	REQUIRE(panel);

	ui.OpenSourceLocation("Assets/Scripts/Stepper.lua", 3);
	harness.Frame(2);
	CHECK(panel->GetModel().GetScript() == "Assets/Scripts/Stepper.lua");
	// A C# error's location goes to the script editor (the file is missing, so nothing starts).
	const auto& notifications = fixture.GetEditor().GetNotifications().GetActive();
	const size_t before = notifications.size();
	ui.OpenSourceLocation("Plugins/Game/Missing.cs", 12);
	harness.Frame(1);
	CHECK(panel->GetModel().GetScript() == "Assets/Scripts/Stepper.lua");
	REQUIRE(notifications.size() == before + 1);
	CHECK(notifications.back().Specification.Title == "Cannot open the script");
}

TEST_CASE("Debugger panel: rows show their text as it is, ## included")
{
	EditorFixture fixture;
	EditorUiHarness harness(fixture);
	constexpr const char* Text = "-- ## Section ### id %d";
	float shown = 0.0f;
	float full = 0.0f;
	float cut = 0.0f;
	harness.SetExtraDraw([&] {
		ImGui::Begin("Rows");
		Widgets::SelectableText("##row", Text);
		shown = ImGui::GetItemRectSize().x;
		full = ImGui::CalcTextSize(Text, nullptr, false).x;
		cut = ImGui::CalcTextSize(Text, nullptr, true).x;
		ImGui::End();
	});
	harness.Frame(2);
	CHECK(shown == doctest::Approx(full));
	CHECK(cut < full);
}
