#include <doctest/doctest.h>

#include "Debug/ProfileCaptureBuilder.h"

#include "Melaphyre/Debug/ProfileAnalysis.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

using namespace Melaphyre;
using Melaphyre::Tests::ProfileCaptureBuilder;

namespace {

	constexpr int64_t Ms = 1'000'000;

	const ProfileTreeNode* FindChild(const ProfileTree& tree, const ProfileTreeNode& parent, ProfileScopeId scope)
	{
		for (uint32_t child : parent.Children)
		{
			if (tree.Nodes[child].Scope == scope)
				return &tree.Nodes[child];
		}
		return nullptr;
	}

}

TEST_SUITE("Profiler")
{
	TEST_CASE("ProfileAnalysis: a frame's tree merges samples of a scope and gives total and self times")
	{
		ProfileCaptureBuilder builder;
		const ProfileScopeId a = builder.Scope("A", ProfileCategory::Physics);
		const ProfileScopeId b = builder.Scope("B", ProfileCategory::Scripts);
		const ProfileScopeId c = builder.Scope("C", ProfileCategory::Audio);
		ProfileFrame& frame = builder.Frame(10 * Ms);
		builder.Sample(frame, a, 1, 5, 1).Sample(frame, b, 2, 3, 2).Sample(frame, a, 6, 8, 1).Sample(frame, c, 8, 9, 1);

		const ProfileTree tree = BuildProfileTree(frame.Lanes[0]);
		REQUIRE(tree.GetRoot().Children.size() == 1);
		const ProfileTreeNode& root = tree.Nodes[tree.GetRoot().Children[0]];
		CHECK(root.Scope == FrameScopeId);
		CHECK(root.Total == 10 * Ms);
		CHECK(root.Self == 3 * Ms);
		const ProfileTreeNode* nodeA = FindChild(tree, root, a);
		REQUIRE(nodeA);
		CHECK(nodeA->Calls == 2);
		CHECK(nodeA->Total == 6 * Ms);
		CHECK(nodeA->Self == 5 * Ms);
		CHECK(nodeA->Depth == 1);
		const ProfileTreeNode* nodeB = FindChild(tree, *nodeA, b);
		REQUIRE(nodeB);
		CHECK(nodeB->Total == 1 * Ms);
		const ProfileTreeNode* nodeC = FindChild(tree, root, c);
		REQUIRE(nodeC);
		CHECK(nodeC->Self == 1 * Ms);

		// The graph stacks the main thread's self time by category: it adds up to the frame.
		const std::array<int64_t, ProfileCategoryCount> categories = ComputeCategoryTimes(frame, builder.Capture);
		int64_t sum = 0;
		for (int64_t time : categories)
			sum += time;
		CHECK(sum == 10 * Ms);
		CHECK(categories[static_cast<size_t>(ProfileCategory::Physics)] == 5 * Ms);
		CHECK(categories[static_cast<size_t>(ProfileCategory::Other)] == 3 * Ms);
	}

	TEST_CASE("ProfileAnalysis: value statistics use nearest-rank percentiles")
	{
		const ProfileValueStats stats = ComputeValueStats({ 3.0, 1.0, 10.0, 2.0 });
		CHECK(stats.Count == 4);
		CHECK(stats.Average == doctest::Approx(4.0));
		CHECK(stats.Min == 1.0);
		CHECK(stats.Max == 10.0);
		CHECK(stats.P50 == 2.0);
		CHECK(stats.P95 == 10.0);
		CHECK(stats.P99 == 10.0);
		const ProfileValueStats empty = ComputeValueStats({});
		CHECK(empty.Count == 0);
		CHECK(empty.Max == 0.0);
	}

	TEST_CASE("ProfileAnalysis: a summary ranks scopes by self and total time over the frames")
	{
		ProfileCaptureBuilder builder;
		const ProfileScopeId physics = builder.Scope("Physics Step", ProfileCategory::Physics);
		const ProfileScopeId solver = builder.Scope("Solver", ProfileCategory::Physics);
		const ProfileScopeId scripts = builder.Scope("Scripts", ProfileCategory::Scripts);
		const int64_t solverTimes[] = { 1, 2, 3, 10 };
		for (int64_t solverTime : solverTimes)
		{
			ProfileFrame& frame = builder.Frame(20 * Ms);
			builder.Sample(frame, physics, 0, 12, 1).Sample(frame, solver, 0, solverTime, 2).Sample(frame, scripts, 12, 16, 1);
		}

		const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 100);
		CHECK(summary.Frames == 4);
		CHECK(summary.Cpu.Average == doctest::Approx(20.0));
		REQUIRE(summary.SlowestByTotal.size() == 3);
		CHECK(summary.SlowestByTotal[0].Scope == physics);
		CHECK(summary.SlowestByTotal[0].Total.Average == doctest::Approx(12.0));
		CHECK(summary.SlowestByTotal[0].FramesRun == 4);
		const ProfileScopeStats& solverStats = *std::find_if(summary.SlowestBySelf.begin(), summary.SlowestBySelf.end(), [&](const ProfileScopeStats& stats) { return stats.Scope == solver; });
		CHECK(solverStats.Self.Average == doctest::Approx(4.0));
		CHECK(solverStats.Self.Max == doctest::Approx(10.0));
		CHECK(solverStats.Self.P50 == doctest::Approx(2.0));
		CHECK(solverStats.Calls == 4);
		// The physics step's self time is what the solver leaves of its 12 ms.
		CHECK(summary.SlowestBySelf[0].Scope == physics);
		CHECK(summary.SlowestBySelf[0].Self.Average == doctest::Approx(8.0));
		CHECK(summary.Categories[static_cast<size_t>(ProfileCategory::Physics)] == doctest::Approx(12.0));

		ProfileSummaryOptions top;
		top.TopScopes = 1;
		CHECK(SummarizeProfile(builder.Capture, 0, 100, top).SlowestBySelf.size() == 1);
		// A range of the frames.
		const ProfileSummary last = SummarizeProfile(builder.Capture, 3, 1);
		CHECK(last.Frames == 1);
		CHECK(last.LastFrame == builder.Capture.Frames[3].Index);
		CHECK(SummarizeProfile(builder.Capture, 10, 5).Frames == 0);
	}

	TEST_CASE("ProfileAnalysis: a recursive scope's total counts the outermost call")
	{
		ProfileCaptureBuilder builder;
		const ProfileScopeId walk = builder.Scope("Walk", ProfileCategory::Other);
		ProfileFrame& frame = builder.Frame(10 * Ms);
		builder.Sample(frame, walk, 0, 8, 1).Sample(frame, walk, 1, 6, 2).Sample(frame, walk, 2, 4, 3);
		const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 1);
		REQUIRE_FALSE(summary.SlowestByTotal.empty());
		CHECK(summary.SlowestByTotal[0].Total.Average == doctest::Approx(8.0));
		CHECK(summary.SlowestByTotal[0].Self.Average == doctest::Approx(8.0));
		CHECK(summary.SlowestByTotal[0].Calls == 3);
	}

	TEST_CASE("ProfileAnalysis: the verdict tells GPU-bound frames from CPU-bound ones")
	{
		ProfileCaptureBuilder builder;
		builder.Capture.Gpu.Supported = true;
		const ProfileScopeId wait = builder.Scope("Wait for GPU", ProfileCategory::Wait);
		const ProfileScopeId opaque = builder.Scope("Opaque", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		const ProfileScopeId view = builder.Scope("Game View", ProfileCategory::Rendering, ProfileScopeKind::Gpu);

		SUBCASE("GPU-bound: the main thread waits for a slow GPU")
		{
			for (int index = 0; index < 3; index++)
			{
				ProfileFrame& frame = builder.Frame(16 * Ms);
				builder.Sample(frame, wait, 4, 15, 1).Gpu(frame, view, 0, 14 * Ms).Gpu(frame, opaque, 1, 12 * Ms);
			}
			const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 3);
			CHECK(summary.GpuFrames == 3);
			CHECK(summary.Gpu.Average == doctest::Approx(14.0));
			CHECK(summary.Wait.Average == doctest::Approx(11.0));
			CHECK(summary.CpuBusy.Average == doctest::Approx(5.0));
			CHECK(summary.Verdict.Bound == ProfileBound::Gpu);
			CHECK(summary.Verdict.Explanation.find("GPU-bound") != std::string::npos);
			REQUIRE(summary.GpuPasses.size() == 2);
			CHECK(summary.GpuPasses[0].Path == std::vector<ProfileScopeId>{ view });
			CHECK(summary.GpuPasses[1].Path == std::vector<ProfileScopeId>{ view, opaque });
			CHECK(summary.GpuPasses[1].Time.Average == doctest::Approx(12.0));
		}
		SUBCASE("CPU-bound: the GPU idles while the main thread works")
		{
			ProfileFrame& frame = builder.Frame(16 * Ms);
			builder.Gpu(frame, view, 0, 3 * Ms);
			const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 1);
			CHECK(summary.Verdict.Bound == ProfileBound::Cpu);
			CHECK_FALSE(summary.Verdict.Limited);
		}
		SUBCASE("A single slow frame does not decide the verdict, and is named")
		{
			// GPU-bound frames, then one that spends half a second on the CPU (pipelines created on first use).
			for (int index = 0; index < 9; index++)
			{
				ProfileFrame& frame = builder.Frame(16 * Ms);
				builder.Sample(frame, wait, 4, 15, 1).Gpu(frame, view, 0, 14 * Ms);
			}
			ProfileFrame& slow = builder.Frame(500 * Ms);
			builder.Gpu(slow, view, 0, 14 * Ms);
			const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 10);
			CHECK(summary.CpuBusy.Average > summary.Gpu.Average);
			CHECK(summary.Verdict.Bound == ProfileBound::Gpu);
			CHECK(summary.Verdict.Explanation.find("slowest frame takes 500") != std::string::npos);
		}
		SUBCASE("Limited: frames are longer than either side needs")
		{
			ProfileFrame& frame = builder.Frame(16 * Ms);
			builder.Sample(frame, wait, 2, 15, 1).Gpu(frame, view, 0, 3 * Ms);
			const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 1);
			CHECK(summary.Verdict.Bound == ProfileBound::Balanced);
			CHECK(summary.Verdict.Limited);
		}
		SUBCASE("Unknown without GPU timings")
		{
			builder.Capture.Gpu = ProfileGpuInfo{ false, "", "the GPU has no timestamp queries" };
			ProfileFrame& frame = builder.Frame(16 * Ms);
			frame.GpuState = ProfileGpuState::Unavailable;
			const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 1);
			CHECK(summary.Verdict.Bound == ProfileBound::Unknown);
			CHECK(summary.Verdict.Explanation.find("timestamp") != std::string::npos);
		}
		SUBCASE("Pending GPU frames are counted, not averaged")
		{
			ProfileFrame& frame = builder.Frame(16 * Ms);
			frame.GpuState = ProfileGpuState::Pending;
			const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 1);
			CHECK(summary.GpuPendingFrames == 1);
			CHECK(summary.GpuFrames == 0);
		}
	}

	TEST_CASE("ProfileAnalysis: the GPU tree lays passes end to end")
	{
		ProfileCaptureBuilder builder;
		const ProfileScopeId view = builder.Scope("Game View", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		const ProfileScopeId shadows = builder.Scope("Shadows", ProfileCategory::Shadows, ProfileScopeKind::Gpu);
		const ProfileScopeId cascade = builder.Scope("Cascade", ProfileCategory::Shadows, ProfileScopeKind::Gpu);
		const ProfileScopeId opaque = builder.Scope("Opaque", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		ProfileFrame& frame = builder.Frame(16 * Ms);
		builder.Gpu(frame, view, 0, 10 * Ms).Gpu(frame, shadows, 1, 4 * Ms).Gpu(frame, cascade, 2, 1 * Ms).Gpu(frame, cascade, 2, 2 * Ms).Gpu(frame, opaque, 1, 5 * Ms);
		const ProfileLane lane = LayOutGpuSamples(frame);
		REQUIRE(lane.Samples.size() == 5);
		CHECK(lane.Samples[1].Begin == 0);
		CHECK(lane.Samples[3].Begin == 1 * Ms);
		CHECK(lane.Samples[4].Begin == 4 * Ms);
		const ProfileTree tree = BuildGpuTree(frame);
		const ProfileTreeNode& root = tree.Nodes[tree.GetRoot().Children.at(0)];
		CHECK(root.Self == 1 * Ms);
		const ProfileTreeNode* shadowNode = FindChild(tree, root, shadows);
		REQUIRE(shadowNode);
		const ProfileTreeNode* cascadeNode = FindChild(tree, *shadowNode, cascade);
		REQUIRE(cascadeNode);
		CHECK(cascadeNode->Calls == 2);
		CHECK(cascadeNode->Total == 3 * Ms);
		const std::array<int64_t, ProfileCategoryCount> categories = ComputeGpuCategoryTimes(frame, builder.Capture);
		CHECK(categories[static_cast<size_t>(ProfileCategory::Shadows)] == 4 * Ms);
		CHECK(categories[static_cast<size_t>(ProfileCategory::Rendering)] == 6 * Ms);
	}

	TEST_CASE("ProfileAnalysis: scripts are ranked by asset and by entity")
	{
		ProfileCaptureBuilder builder;
		const ProfileScopeId enemyUpdate = builder.Scope("Enemy.OnUpdate", ProfileCategory::Scripts, ProfileScopeKind::Script, "Assets/Scripts/Enemy.lua");
		const ProfileScopeId enemyLate = builder.Scope("Enemy.OnLateUpdate", ProfileCategory::Scripts, ProfileScopeKind::Script, "Assets/Scripts/Enemy.lua");
		const ProfileScopeId playerUpdate = builder.Scope("Player.OnUpdate", ProfileCategory::Scripts, ProfileScopeKind::Script, "Assets/Scripts/Player.lua");
		const ProfileScopeId raycast = builder.Scope("Physics.Raycast", ProfileCategory::Physics);
		builder.Capture.ContextNames[11] = "Goblin";
		builder.Capture.ContextNames[12] = "Orc";
		builder.Capture.ContextNames[20] = "Hero";
		for (int index = 0; index < 2; index++)
		{
			ProfileFrame& frame = builder.Frame(20 * Ms);
			builder.Sample(frame, enemyUpdate, 0, 5, 1, 11).Sample(frame, raycast, 1, 4, 2);
			builder.Sample(frame, enemyUpdate, 5, 6, 1, 12);
			builder.Sample(frame, enemyLate, 6, 7, 1, 12);
			builder.Sample(frame, playerUpdate, 7, 9, 1, 20);
		}
		const ProfileScriptSummary summary = SummarizeScripts(builder.Capture, 0, 2);
		CHECK(summary.Frames == 2);
		REQUIRE(summary.Scripts.size() == 2);
		CHECK(summary.Scripts[0].Script == "Assets/Scripts/Enemy.lua");
		CHECK(summary.Scripts[0].Total.Average == doctest::Approx(7.0));
		CHECK(summary.Scripts[0].Entities == 2);
		CHECK(summary.Scripts[0].Calls == 6);
		REQUIRE(summary.Scripts[0].Callbacks.size() == 2);
		CHECK(summary.Scripts[0].Callbacks[0].Callback == "OnUpdate");
		CHECK(summary.Scripts[0].Callbacks[0].TotalAverage == doctest::Approx(6.0));
		REQUIRE(summary.Instances.size() == 3);
		CHECK(summary.Instances[0].Entity == 11);
		CHECK(summary.Instances[0].EntityName == "Goblin");
		CHECK(summary.Instances[0].Total.Average == doctest::Approx(5.0));
		CHECK(summary.Instances[0].SelfAverage == doctest::Approx(2.0));
		// Equal totals keep the (script, entity) order.
		CHECK(summary.Instances[1].EntityName == "Orc");
		CHECK(SummarizeScripts(builder.Capture, 0, 2, 1).Instances.size() == 1);
		CHECK(std::string(ProfileScriptCallbackName("Enemy.OnUpdate")) == "OnUpdate");
		CHECK(std::string(ProfileScriptCallbackName("Frame")) == "Frame");
	}

	TEST_CASE("ProfileAnalysis: counters give their range over the frames that set them")
	{
		ProfileCaptureBuilder builder;
		builder.Capture.CounterInfos.push_back(ProfileCounterInfo{ "Draw Calls", ProfileCounterUnit::Count, ProfileCategory::Rendering });
		builder.Capture.CounterInfos.push_back(ProfileCounterInfo{ "Never Set", ProfileCounterUnit::Count, ProfileCategory::Other });
		const double draws[] = { 10.0, 30.0, 20.0 };
		for (double value : draws)
		{
			ProfileFrame& frame = builder.Frame(16 * Ms);
			frame.Counters = { value, ProfileCounterNotSet };
		}
		const ProfileSummary summary = SummarizeProfile(builder.Capture, 0, 3);
		REQUIRE(summary.Counters.size() == 1);
		CHECK(summary.Counters[0].Counter == 0);
		CHECK(summary.Counters[0].Value.Average == doctest::Approx(20.0));
		CHECK(summary.Counters[0].Value.Max == 30.0);
		CHECK(summary.Counters[0].Last == 20.0);
	}
}
