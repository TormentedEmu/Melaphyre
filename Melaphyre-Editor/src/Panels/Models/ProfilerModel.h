#pragma once

#include "Melaphyre/Debug/ProfileAnalysis.h"
#include "Melaphyre/Debug/ProfileTypes.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// What the Profiler panel draws (Docs/Design/Profiler.md §8), computed without ImGui so it can be tested: the
// frame-time graph's bars, a frame's hierarchy as sorted rows, and its timeline's lanes with zoom and pan.

namespace Melaphyre::ProfilerModel {

	// --- The frame-time graph ----------------------------------------------------------------------------

	// One frame: the main thread's time stacked by category and the GPU's stacked by pass category
	// (milliseconds; no GPU part when its timings are not complete).
	struct GraphBar
	{
		uint64_t Frame = 0;
		std::array<float, ProfileCategoryCount> Cpu = {};
		std::array<float, ProfileCategoryCount> Gpu = {};
		float CpuTotal = 0.0f;
		std::optional<float> GpuTotal;
	};

	GraphBar BuildBar(const ProfileFrame& frame, const ProfileFrameSet& tables);
	// The bars of the newest `maxBars` frames of a set, oldest first.
	std::vector<GraphBar> BuildGraph(const ProfileFrameSet& frames, size_t maxBars);
	// The CPU or the GPU half of the graph; each has its own scale (a GPU far faster than the CPU still shows
	// its passes).
	enum class GraphSide : uint8_t
	{
		Cpu = 0,
		Gpu
	};
	// A side's scale in milliseconds: the smallest of 1, 2, 4, 8, 16.7, 33.3, 66.7, 100, 200, ... that its
	// tallest bar fits under (so the 60 and 30 fps lines stay meaningful).
	float GraphScale(const std::vector<GraphBar>& bars, GraphSide side);
	// The bar under a position along the graph (0 = left edge), given each bar's width; nullopt between
	// bars' end and the graph's right edge.
	std::optional<size_t> BarAt(float x, float barWidth, size_t barCount);

	// --- The hierarchy ------------------------------------------------------------------------------------

	enum class HierarchyColumn : uint8_t
	{
		Name = 0,
		Total,
		Self,
		Calls,
		Order // the order they ran in
	};

	struct HierarchyRow
	{
		uint32_t Node = 0; // in the tree
		uint16_t Depth = 0;
		bool HasChildren = false;
		uint64_t Key = 0; // NodeKey
	};

	// A node's identity across frames: its path of scopes (expansion state survives a new frame).
	uint64_t NodeKey(const ProfileTree& tree, uint32_t node);
	// The tree's rows: each expanded node's children right after it, siblings sorted by `column` (ties and
	// names in a stable order).
	std::vector<HierarchyRow> FlattenTree(const ProfileTree& tree, const ProfileFrameSet& names, const std::function<bool(uint64_t key)>& expanded, HierarchyColumn column, bool descending);

	// --- The timeline -------------------------------------------------------------------------------------

	struct TimelineLane
	{
		std::string Name;
		bool Gpu = false;   // GPU passes laid end to end from the frame's start
		uint16_t Rows = 0;  // nesting depth + 1
		std::vector<ProfileSample> Samples; // times relative to the frame's start
	};

	// The frame's threads (main first) and its GPU passes as lanes.
	std::vector<TimelineLane> BuildTimeline(const ProfileFrame& frame, const ProfileFrameSet& names);

	// The visible part of a frame's timeline, in nanoseconds from the frame's start.
	struct TimelineView
	{
		double Start = 0.0;
		double Duration = 0.0;

		bool operator==(const TimelineView&) const = default;
	};

	// The whole frame (at least 1 µs).
	TimelineView FitTimeline(int64_t frameDuration);
	// Zooms by `factor` (> 1 zooms in) keeping the point at `anchor` (0..1 across the view) in place; the
	// view stays within [−10 %, 110 %] of the frame and at least 1 µs wide.
	TimelineView ZoomTimeline(const TimelineView& view, double factor, double anchor, int64_t frameDuration);
	// Moves the view by `fraction` of its width (positive: later).
	TimelineView PanTimeline(const TimelineView& view, double fraction, int64_t frameDuration);

	// The timeline ruler's step in nanoseconds: the smallest 1, 2 or 5 × 10^n (at least 1 µs) that puts ticks
	// at least `pixels` apart.
	double TimelineTickStep(double nanosecondsPerPixel, float pixels);

	// "1.24 ms", "86 µs", "1.20 s".
	std::string FormatDuration(double milliseconds);
	// A counter's value in its unit ("12,345", "4.20 MB").
	std::string FormatCounter(double value, ProfileCounterUnit unit);

}
