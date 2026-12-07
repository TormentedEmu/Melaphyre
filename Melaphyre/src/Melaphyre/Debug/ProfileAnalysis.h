#pragma once

#include "Melaphyre/Debug/ProfileTypes.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Questions asked of recorded frames (Docs/Design/Profiler.md §6): one frame's hierarchy, the slowest
// scopes over many frames, GPU passes, counters, the slowest scripts and whether the CPU or the GPU
// bounds the frame. The editor's Profiler panel and the profiler.* commands share it.

namespace Melaphyre {

	// --- One frame's hierarchy --------------------------------------------------------------------------

	// Samples of one scope under the same parent merge into one node (a script's OnUpdate on 50 entities
	// is one node of 50 calls).
	struct ProfileTreeNode
	{
		ProfileScopeId Scope = 0;
		uint32_t Calls = 0;
		int64_t Total = 0; // nanoseconds, children included
		int64_t Self = 0;  // nanoseconds, children excluded
		uint32_t Parent = 0;
		uint16_t Depth = 0; // 0: a root of the lane
		std::vector<uint32_t> Children;
	};

	struct ProfileTree
	{
		// Nodes[0] is a virtual root whose children are the lane's roots; it has no scope of its own.
		std::vector<ProfileTreeNode> Nodes;

		const ProfileTreeNode& GetRoot() const { return Nodes.front(); }
	};

	ProfileTree BuildProfileTree(const ProfileLane& lane);
	// The GPU passes of a frame (durations only: a pass's self time is its duration minus its children's).
	ProfileTree BuildGpuTree(const ProfileFrame& frame);
	// The GPU passes as samples laid end to end (the GPU reports durations, not start times): for
	// timelines and trees. A pass's first child starts with it; siblings follow each other.
	ProfileLane LayOutGpuSamples(const ProfileFrame& frame);

	// Each sample's self time (its duration minus its direct children's), parallel to lane.Samples.
	void ComputeSelfTimes(const ProfileLane& lane, std::vector<int64_t>& self);

	// The main thread's self time per category for one frame: what the frame-time graph stacks. Wait time
	// is in the Wait category; the frame scope's own time (code outside any scope) in Other.
	std::array<int64_t, ProfileCategoryCount> ComputeCategoryTimes(const ProfileFrame& frame, const ProfileFrameSet& tables);
	// The GPU passes' self time per category for one frame (the GPU graph).
	std::array<int64_t, ProfileCategoryCount> ComputeGpuCategoryTimes(const ProfileFrame& frame, const ProfileFrameSet& tables);

	// Time the main thread spent in Wait scopes (outermost ones only), in nanoseconds.
	int64_t ComputeWaitTime(const ProfileFrame& frame, const ProfileFrameSet& tables);

	// --- Many frames ------------------------------------------------------------------------------------

	struct ProfileValueStats
	{
		uint32_t Count = 0; // values (frames) behind the numbers
		double Average = 0.0;
		double Min = 0.0;
		double Max = 0.0;
		double P50 = 0.0;
		double P95 = 0.0;
		double P99 = 0.0;
	};

	// Nearest-rank statistics of `values` and `zeros` more zeros (the frames a scope did not run in, kept
	// implicit); no values gives zeros.
	ProfileValueStats ComputeValueStats(std::vector<double> values, size_t zeros = 0);

	// A scope over the analysed frames: its time per frame (milliseconds; 0 in frames that did not run it).
	struct ProfileScopeStats
	{
		ProfileScopeId Scope = 0;
		ProfileValueStats Total;
		ProfileValueStats Self;
		uint64_t Calls = 0;      // over every frame
		uint32_t FramesRun = 0;  // frames in which it ran at least once
	};

	// A GPU pass in its place in the hierarchy (the Game view's "Opaque" and the Scene view's are two).
	struct ProfileGpuPassStats
	{
		std::vector<ProfileScopeId> Path; // from the top-level pass down to this one
		ProfileValueStats Time;           // milliseconds per frame (frames with complete GPU timings only)
		uint64_t Calls = 0;
	};

	struct ProfileCounterStats
	{
		ProfileCounterId Counter = 0;
		ProfileValueStats Value; // over the frames that set it
		double Last = 0.0;
	};

	enum class ProfileBound : uint8_t
	{
		Unknown = 0, // no frames, or no GPU timings to compare with
		Cpu,
		Gpu,
		Balanced
	};

	std::string_view ProfileBoundName(ProfileBound bound);

	struct ProfileVerdict
	{
		ProfileBound Bound = ProfileBound::Unknown;
		// The frame rate is held back by something else (VSync, the frame limiter): the frames are longer
		// than both the main thread's work and the GPU's.
		bool Limited = false;
		std::string Explanation;
	};

	struct ProfileSummaryOptions
	{
		// The slowest scopes listed (by self time and by total time); 0 = every scope.
		uint32_t TopScopes = 20;
		// Only the main thread's lane (true), or every thread's (false).
		bool MainThreadOnly = false;
	};

	struct ProfileSummary
	{
		uint32_t Frames = 0;
		uint64_t FirstFrame = 0; // frame indices
		uint64_t LastFrame = 0;
		// Milliseconds per frame: the main thread's frame scope, the part of it spent waiting (Wait scopes),
		// the rest ("busy"), and the GPU (frames whose GPU timings are complete).
		ProfileValueStats Cpu;
		ProfileValueStats Wait;
		ProfileValueStats CpuBusy;
		ProfileValueStats Gpu;
		// Frames with complete GPU timings, pending ones, and ones without (none recorded or unavailable).
		uint32_t GpuFrames = 0;
		uint32_t GpuPendingFrames = 0;
		std::vector<ProfileScopeStats> SlowestBySelf;
		std::vector<ProfileScopeStats> SlowestByTotal;
		std::vector<ProfileGpuPassStats> GpuPasses; // every pass, in the order the GPU ran them
		std::vector<ProfileCounterStats> Counters;  // in counter order
		// The main thread's self time per category (milliseconds per frame, averaged).
		std::array<double, ProfileCategoryCount> Categories = {};
		uint32_t TruncatedFrames = 0;
		ProfileVerdict Verdict;
	};

	// Summarizes frames [first, first + count) of a set (clamped to the set).
	ProfileSummary SummarizeProfile(const ProfileFrameSet& frames, size_t first, size_t count, const ProfileSummaryOptions& options = {});

	// --- Scripts ----------------------------------------------------------------------------------------

	struct ProfileScriptCallbackStats
	{
		std::string Callback; // "OnUpdate"
		double TotalAverage = 0.0; // milliseconds per frame
		uint64_t Calls = 0;
	};

	// One script on one entity (or, with Entity = 0, a script over every entity).
	struct ProfileScriptStats
	{
		std::string Script;     // the script asset's path
		uint64_t Entity = 0;    // the entity's UUID; 0 for a whole script
		std::string EntityName; // when it was known
		ProfileValueStats Total; // milliseconds per frame, the script's calls included in each other excluded
		double SelfAverage = 0.0;
		uint64_t Calls = 0;
		uint32_t Entities = 0; // whole scripts: the entities it ran on
		std::vector<ProfileScriptCallbackStats> Callbacks; // slowest first
	};

	struct ProfileScriptSummary
	{
		uint32_t Frames = 0;
		std::vector<ProfileScriptStats> Scripts;  // per script asset, slowest first
		std::vector<ProfileScriptStats> Instances; // per script and entity, slowest first
	};

	// The scripts' callbacks (ProfileScopeKind::Script scopes) over frames [first, first + count).
	// `top`: the slowest entries kept in each list (0 = all).
	ProfileScriptSummary SummarizeScripts(const ProfileFrameSet& frames, size_t first, size_t count, uint32_t top = 20);

	// "Player.OnUpdate" → "OnUpdate"; other names stay.
	std::string_view ProfileScriptCallbackName(std::string_view scopeName);

}
