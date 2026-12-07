#include <doctest/doctest.h>

#include "Debug/ProfileCaptureBuilder.h"
#include "Debug/ProfilerTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Editor/ProfilerSession.h"
#include "Panels/Models/ProfilerModel.h"
#include "Panels/ProfilerPanel.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Debug/Profiler.h"

#include <imgui.h>

#include <optional>
#include <set>
#include <string>
#include <vector>

// The Profiler panel (Docs/Design/Profiler.md §8): its model without ImGui (graph bars and scale, sorted
// hierarchy rows, timeline zoom and pan, formatting), and the panel in the UI harness: it draws every tab
// without ID conflicts, and clicking the graph selects a frame and pauses recording through the commands.

using namespace Melaphyre;
using Melaphyre::Tests::ProfileCaptureBuilder;

namespace {

	constexpr int64_t Ms = 1'000'000;

	ProfilerPanel& OpenProfiler(Tests::EditorUiHarness& harness, Tests::EditorFixture& fixture)
	{
		fixture.Call("editor.openWindow", Json{ { "window", "Profiler" } });
		harness.Frame(3);
		auto* panel = dynamic_cast<ProfilerPanel*>(harness.GetUI().FindPanel("Profiler"));
		REQUIRE(panel != nullptr);
		REQUIRE(panel->IsOpen());
		return *panel;
	}

	// Frames with work in several categories on two threads, scripts and GPU passes.
	void RecordFrames(ProfilerTestFixture& clock, int count)
	{
		const ProfileScopeId physics = Profiler::RegisterScope("Panel Test Physics", ProfileCategory::Physics);
		const ProfileScopeId script = Profiler::RegisterScope("Mover.OnUpdate", ProfileCategory::Scripts, ProfileScopeKind::Script, "Assets/Scripts/Mover.lua");
		const ProfileScopeId pass = Profiler::RegisterScope("Panel Test Pass", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		Profiler::SetEnabled(true);
		for (int index = 0; index < count; index++)
		{
			Profiler::BeginFrame();
			const uint64_t frame = Profiler::GetCurrentFrameIndex();
			{
				ProfileScope a(physics);
				clock.Advance(2);
				ProfileScope b(script, 77);
				clock.Advance(1 + index % 3);
			}
			Profiler::NoteGpuWork(frame);
			Profiler::EndFrame();
			const std::vector<ProfileGpuSample> gpu = { { 3 * Ms, pass, 0 } };
			Profiler::DeliverGpuResults(frame, gpu, ProfileGpuState::Complete);
		}
	}

}

TEST_SUITE("Profiler")
{
	TEST_CASE("Profiler panel model: graph bars stack categories and the scale keeps the frame-rate lines")
	{
		ProfileCaptureBuilder builder;
		const ProfileScopeId physics = builder.Scope("Physics", ProfileCategory::Physics);
		const ProfileScopeId view = builder.Scope("View", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		for (int index = 0; index < 5; index++)
		{
			ProfileFrame& frame = builder.Frame((10 + index) * Ms);
			builder.Sample(frame, physics, 0, 4, 1).Gpu(frame, view, 0, 6 * Ms);
		}
		builder.Capture.Frames.back().GpuState = ProfileGpuState::Pending;
		const std::vector<ProfilerModel::GraphBar> bars = ProfilerModel::BuildGraph(builder.Capture, 3);
		REQUIRE(bars.size() == 3);
		CHECK(bars.front().Frame == builder.Capture.Frames[2].Index);
		CHECK(bars[0].Cpu[static_cast<size_t>(ProfileCategory::Physics)] == doctest::Approx(4.0f));
		CHECK(bars[0].CpuTotal == doctest::Approx(12.0f));
		REQUIRE(bars[0].GpuTotal.has_value());
		CHECK(*bars[0].GpuTotal == doctest::Approx(6.0f));
		CHECK_FALSE(bars[2].GpuTotal.has_value());
		CHECK(ProfilerModel::GraphScale(bars, ProfilerModel::GraphSide::Cpu) == doctest::Approx(1000.0f / 60.0f));
		// The GPU half has its own scale: 6 ms passes are not a sliver under a 16.7 ms CPU scale.
		CHECK(ProfilerModel::GraphScale(bars, ProfilerModel::GraphSide::Gpu) == doctest::Approx(8.0f));
		ProfilerModel::GraphBar slow;
		slow.CpuTotal = 2500.0f;
		CHECK(ProfilerModel::GraphScale({ slow }, ProfilerModel::GraphSide::Cpu) == doctest::Approx(3000.0f));
		CHECK(ProfilerModel::GraphScale({ slow }, ProfilerModel::GraphSide::Gpu) == doctest::Approx(1.0f));
		CHECK(ProfilerModel::BarAt(9.0f, 4.0f, 3) == std::optional<size_t>(2));
		CHECK_FALSE(ProfilerModel::BarAt(13.0f, 4.0f, 3).has_value());
		CHECK_FALSE(ProfilerModel::BarAt(-1.0f, 4.0f, 3).has_value());
	}

	TEST_CASE("Profiler panel model: hierarchy rows follow expansion and sort siblings")
	{
		ProfileCaptureBuilder builder;
		const ProfileScopeId a = builder.Scope("Alpha", ProfileCategory::Physics);
		const ProfileScopeId b = builder.Scope("Beta", ProfileCategory::Scripts);
		const ProfileScopeId c = builder.Scope("Gamma", ProfileCategory::Audio);
		ProfileFrame& frame = builder.Frame(20 * Ms);
		builder.Sample(frame, a, 0, 2, 1).Sample(frame, c, 0, 1, 2).Sample(frame, b, 2, 10, 1).Sample(frame, b, 10, 12, 1);
		const ProfileTree tree = BuildProfileTree(frame.Lanes[0]);
		const uint64_t rootKey = ProfilerModel::NodeKey(tree, tree.GetRoot().Children[0]);

		std::set<uint64_t> expanded = { rootKey };
		auto isExpanded = [&](uint64_t key) { return expanded.contains(key); };
		std::vector<ProfilerModel::HierarchyRow> rows = ProfilerModel::FlattenTree(tree, builder.Capture, isExpanded, ProfilerModel::HierarchyColumn::Total, true);
		REQUIRE(rows.size() == 3);
		CHECK(tree.Nodes[rows[1].Node].Scope == b); // 10 ms before 2 ms
		CHECK(tree.Nodes[rows[2].Node].Scope == a);
		CHECK(rows[2].HasChildren);
		CHECK(rows[1].Depth == 1);

		expanded.insert(rows[2].Key);
		rows = ProfilerModel::FlattenTree(tree, builder.Capture, isExpanded, ProfilerModel::HierarchyColumn::Name, false);
		REQUIRE(rows.size() == 4);
		CHECK(tree.Nodes[rows[1].Node].Scope == a);
		CHECK(tree.Nodes[rows[2].Node].Scope == c);
		CHECK(rows[2].Depth == 2);
		CHECK(tree.Nodes[rows[3].Node].Scope == b);
		rows = ProfilerModel::FlattenTree(tree, builder.Capture, isExpanded, ProfilerModel::HierarchyColumn::Calls, true);
		CHECK(tree.Nodes[rows[1].Node].Scope == b); // two calls
		rows = ProfilerModel::FlattenTree(tree, builder.Capture, isExpanded, ProfilerModel::HierarchyColumn::Order, false);
		CHECK(tree.Nodes[rows[1].Node].Scope == a); // the order they ran in
		// The same path gives the same key in another frame.
		ProfileFrame& next = builder.Frame(20 * Ms);
		builder.Sample(next, a, 0, 2, 1);
		const ProfileTree nextTree = BuildProfileTree(next.Lanes[0]);
		CHECK(ProfilerModel::NodeKey(nextTree, nextTree.Nodes[nextTree.GetRoot().Children[0]].Children[0]) == rows[1].Key);
	}

	TEST_CASE("Profiler panel model: the timeline zooms around a point, pans and stays near the frame")
	{
		const int64_t frame = 10 * Ms;
		const ProfilerModel::TimelineView fit = ProfilerModel::FitTimeline(frame);
		CHECK(fit.Start == 0.0);
		CHECK(fit.Duration == doctest::Approx(10.0e6));
		const ProfilerModel::TimelineView zoomed = ProfilerModel::ZoomTimeline(fit, 2.0, 0.5, frame);
		CHECK(zoomed.Duration == doctest::Approx(5.0e6));
		CHECK(zoomed.Start == doctest::Approx(2.5e6));
		const ProfilerModel::TimelineView left = ProfilerModel::ZoomTimeline(fit, 4.0, 0.0, frame);
		CHECK(left.Start == doctest::Approx(0.0));
		const ProfilerModel::TimelineView panned = ProfilerModel::PanTimeline(zoomed, 10.0, frame);
		CHECK(panned.Start + panned.Duration == doctest::Approx(11.0e6)); // 10 % past the end at most
		const ProfilerModel::TimelineView out = ProfilerModel::ZoomTimeline(fit, 0.01, 0.5, frame);
		CHECK(out.Duration == doctest::Approx(12.0e6));
		const ProfilerModel::TimelineView deep = ProfilerModel::ZoomTimeline(fit, 1.0e9, 0.5, frame);
		CHECK(deep.Duration == doctest::Approx(1000.0));
		CHECK(ProfilerModel::ZoomTimeline(fit, -1.0, 0.5, frame) == fit);
		CHECK(ProfilerModel::TimelineTickStep(1000.0, 90.0f) == doctest::Approx(100000.0));
		CHECK(ProfilerModel::TimelineTickStep(10.0, 90.0f) == doctest::Approx(1000.0));
		CHECK(ProfilerModel::TimelineTickStep(25000.0, 100.0f) == doctest::Approx(5.0e6));

		ProfileCaptureBuilder builder;
		const ProfileScopeId scope = builder.Scope("Work", ProfileCategory::Other);
		const ProfileScopeId pass = builder.Scope("Pass", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		ProfileFrame& recorded = builder.Frame(frame);
		builder.Sample(recorded, scope, 2, 5, 1).Gpu(recorded, pass, 0, 3 * Ms);
		const std::vector<ProfilerModel::TimelineLane> lanes = ProfilerModel::BuildTimeline(recorded, builder.Capture);
		REQUIRE(lanes.size() == 2);
		CHECK(lanes[0].Name == "Main Thread");
		CHECK(lanes[0].Rows == 2);
		CHECK(lanes[0].Samples[1].Begin == 2 * Ms);
		CHECK(lanes[1].Gpu);
		CHECK(lanes[1].Samples[0].GetDuration() == 3 * Ms);
	}

	TEST_CASE("Profiler panel model: durations and counters read well")
	{
		CHECK(ProfilerModel::FormatDuration(1.2345) == "1.23 ms");
		CHECK(ProfilerModel::FormatDuration(0.05) == "50 µs");
		CHECK(ProfilerModel::FormatDuration(2500.0) == "2.50 s");
		CHECK(ProfilerModel::FormatCounter(1234567.0, ProfileCounterUnit::Count) == "1,234,567");
		CHECK(ProfilerModel::FormatCounter(12.0, ProfileCounterUnit::Count) == "12");
		CHECK(ProfilerModel::FormatCounter(-1500.0, ProfileCounterUnit::Count) == "-1,500");
		CHECK(ProfilerModel::FormatCounter(3.0 * 1024 * 1024, ProfileCounterUnit::Bytes) == "3.00 MB");
		CHECK(ProfilerModel::FormatCounter(512.0, ProfileCounterUnit::Bytes) == "512 B");
	}

	TEST_CASE("Editor UI harness: the Profiler panel draws every tab and clicking a frame selects it and pauses")
	{
		ProfilerTestFixture clock;
		Tests::EditorFixture fixture(true, "Empty");
		Tests::EditorUiHarness harness(fixture);
		harness.Frame(2);
		ProfilerPanel& panel = OpenProfiler(harness, fixture);

		// Empty, then with frames recorded while the harness draws nothing of its own.
		harness.SweepMouse();
		RecordFrames(clock, 40);
		CHECK(Profiler::IsEnabled());
		harness.Frame(2);
		const ImVec2 min = panel.GetGraphMin();
		const ImVec2 max = panel.GetGraphMax();
		REQUIRE(max.x > min.x + 50.0f);
		REQUIRE(max.y > min.y + 20.0f);

		// Every tab, chosen with profiler.select (the panel shows the session's tab).
		for (const ProfilerTab tab : { ProfilerTab::Timeline, ProfilerTab::Gpu, ProfilerTab::Counters, ProfilerTab::Scripts, ProfilerTab::Hierarchy })
		{
			CAPTURE(ProfilerTabName(tab));
			fixture.Call("profiler.select", Json{ { "tab", ProfilerTabName(tab) } });
			harness.Frame(3);
			CHECK(panel.GetTab() == tab);
			CHECK(fixture.GetEditor().GetProfilerSession().GetTab() == tab);
			harness.SweepMouse();
		}
		CHECK(Profiler::IsEnabled());
		// A click on a tab is the same command.
		harness.Click(panel.GetTabCenter(ProfilerTab::Counters));
		harness.Frame(2);
		CHECK(fixture.GetEditor().GetProfilerSession().GetTab() == ProfilerTab::Counters);
		CHECK(panel.GetTab() == ProfilerTab::Counters);
		fixture.Call("profiler.select", Json{ { "tab", "hierarchy" } });
		harness.Frame(3);
		REQUIRE(panel.GetTab() == ProfilerTab::Hierarchy);

		// The hierarchy: the frame's root starts open with its children indented under it, stays open from
		// frame to frame, and a click closes it.
		const std::vector<ImVec2> rows = panel.GetHierarchyRows();
		REQUIRE(rows.size() >= 2);
		CHECK(rows[1].x > rows[0].x + 4.0f);
		harness.Frame(2);
		CHECK(panel.GetHierarchyRows().size() == rows.size());
		harness.Click(ImVec2(rows[0].x + 40.0f, rows[0].y + 4.0f));
		harness.Frame(2);
		CHECK(panel.GetHierarchyRows().size() == 1);
		harness.SweepMouse();

		// A click on the graph's left part selects one of the frames and stops the recording (view state:
		// nothing to undo).
		const size_t undoPosition = fixture.GetEditor().GetUndo().GetPosition();
		const ImVec2 target(min.x + 6.0f, (min.y + max.y) * 0.5f);
		harness.Click(target);
		harness.Frame(2);
		const std::optional<uint64_t> selected = fixture.GetEditor().GetProfilerSession().GetSelectedFrame();
		REQUIRE(selected.has_value());
		CHECK(Profiler::GetHistory().FindFrame(*selected).has_value());
		CHECK_FALSE(Profiler::IsEnabled());
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == undoPosition);

		// The timeline zooms with the wheel over it.
		fixture.Call("profiler.select", Json{ { "tab", "timeline" } });
		harness.Frame(3);
		REQUIRE(panel.GetTab() == ProfilerTab::Timeline);
		const ProfilerModel::TimelineView before = panel.GetTimelineView();
		harness.MoveMouse(ImVec2((min.x + max.x) * 0.5f, max.y + 120.0f));
		ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
		harness.Frame(2);
		CHECK(panel.GetTimelineView().Duration < before.Duration);
	}
}
