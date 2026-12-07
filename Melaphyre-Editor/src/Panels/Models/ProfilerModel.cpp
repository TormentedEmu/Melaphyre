#include "ProfilerModel.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace Melaphyre::ProfilerModel {

	namespace {

		constexpr double MinimumViewNanoseconds = 1000.0; // 1 µs

		std::string_view ScopeName(const ProfileFrameSet& names, ProfileScopeId scope)
		{
			const ProfileScopeInfo* info = names.FindScope(scope);
			return info ? std::string_view(info->Name) : std::string_view();
		}

		// Moves a view back inside [−10 %, 110 %] of the frame.
		TimelineView Clamp(TimelineView view, int64_t frameDuration)
		{
			const double frame = std::max<double>(static_cast<double>(frameDuration), MinimumViewNanoseconds);
			const double margin = frame * 0.1;
			view.Duration = std::min(std::max(view.Duration, MinimumViewNanoseconds), frame + 2.0 * margin);
			view.Start = std::min(std::max(view.Start, -margin), frame + margin - view.Duration);
			return view;
		}

	}

	GraphBar BuildBar(const ProfileFrame& frame, const ProfileFrameSet& tables)
	{
		GraphBar bar;
		bar.Frame = frame.Index;
		const std::array<int64_t, ProfileCategoryCount> cpu = ComputeCategoryTimes(frame, tables);
		for (size_t category = 0; category < ProfileCategoryCount; category++)
			bar.Cpu[category] = static_cast<float>(ProfileToMilliseconds(cpu[category]));
		bar.CpuTotal = static_cast<float>(ProfileToMilliseconds(frame.GetDuration()));
		if (const std::optional<int64_t> gpuTime = frame.GetGpuTime())
		{
			const std::array<int64_t, ProfileCategoryCount> gpu = ComputeGpuCategoryTimes(frame, tables);
			for (size_t category = 0; category < ProfileCategoryCount; category++)
				bar.Gpu[category] = static_cast<float>(ProfileToMilliseconds(gpu[category]));
			bar.GpuTotal = static_cast<float>(ProfileToMilliseconds(*gpuTime));
		}
		return bar;
	}

	std::vector<GraphBar> BuildGraph(const ProfileFrameSet& frames, size_t maxBars)
	{
		std::vector<GraphBar> bars;
		const size_t count = std::min(frames.GetFrameCount(), maxBars);
		bars.reserve(count);
		for (size_t position = frames.GetFrameCount() - count; position < frames.GetFrameCount(); position++)
			bars.push_back(BuildBar(frames.GetFrame(position), frames));
		return bars;
	}

	float GraphScale(const std::vector<GraphBar>& bars, GraphSide side)
	{
		float tallest = 0.0f;
		for (const GraphBar& bar : bars)
			tallest = std::max(tallest, side == GraphSide::Cpu ? bar.CpuTotal : bar.GpuTotal.value_or(0.0f));
		constexpr float Steps[] = { 1.0f, 2.0f, 4.0f, 8.0f, 1000.0f / 60.0f, 1000.0f / 30.0f, 1000.0f / 15.0f, 100.0f, 200.0f, 500.0f, 1000.0f };
		for (float step : Steps)
		{
			if (tallest <= step)
				return step;
		}
		// Seconds-long frames (a pause at a breakpoint): whole seconds.
		return std::ceil(tallest / 1000.0f) * 1000.0f;
	}

	std::optional<size_t> BarAt(float x, float barWidth, size_t barCount)
	{
		if (x < 0.0f || barWidth <= 0.0f)
			return std::nullopt;
		const size_t index = static_cast<size_t>(x / barWidth);
		if (index >= barCount)
			return std::nullopt;
		return index;
	}

	uint64_t NodeKey(const ProfileTree& tree, uint32_t node)
	{
		// FNV-1a over the path's scope ids, root first.
		std::vector<ProfileScopeId> path;
		for (uint32_t current = node; current != 0 && current < tree.Nodes.size(); current = tree.Nodes[current].Parent)
			path.push_back(tree.Nodes[current].Scope);
		uint64_t hash = 14695981039346656037ull;
		for (auto it = path.rbegin(); it != path.rend(); ++it)
		{
			for (int shift = 0; shift < 32; shift += 8)
			{
				hash ^= (*it >> shift) & 0xFFu;
				hash *= 1099511628211ull;
			}
		}
		return hash;
	}

	std::vector<HierarchyRow> FlattenTree(const ProfileTree& tree, const ProfileFrameSet& names, const std::function<bool(uint64_t key)>& expanded, HierarchyColumn column, bool descending)
	{
		std::vector<HierarchyRow> rows;
		if (tree.Nodes.empty())
			return rows;
		auto less = [&](uint32_t a, uint32_t b) {
			const ProfileTreeNode& left = tree.Nodes[a];
			const ProfileTreeNode& right = tree.Nodes[b];
			switch (column)
			{
				case HierarchyColumn::Name:
				{
					const int order = ScopeName(names, left.Scope).compare(ScopeName(names, right.Scope));
					if (order != 0)
						return descending ? order > 0 : order < 0;
					break;
				}
				case HierarchyColumn::Total:
					if (left.Total != right.Total)
						return descending ? left.Total > right.Total : left.Total < right.Total;
					break;
				case HierarchyColumn::Self:
					if (left.Self != right.Self)
						return descending ? left.Self > right.Self : left.Self < right.Self;
					break;
				case HierarchyColumn::Calls:
					if (left.Calls != right.Calls)
						return descending ? left.Calls > right.Calls : left.Calls < right.Calls;
					break;
				case HierarchyColumn::Order:
					break;
			}
			return a < b; // recording order
		};
		// Depth-first with an explicit stack (deep trees never recurse).
		std::vector<uint32_t> stack;
		std::vector<uint32_t> children = tree.GetRoot().Children;
		std::sort(children.begin(), children.end(), less);
		stack.assign(children.rbegin(), children.rend());
		while (!stack.empty())
		{
			const uint32_t node = stack.back();
			stack.pop_back();
			const ProfileTreeNode& current = tree.Nodes[node];
			HierarchyRow& row = rows.emplace_back();
			row.Node = node;
			row.Depth = current.Depth;
			row.HasChildren = !current.Children.empty();
			row.Key = NodeKey(tree, node);
			if (!row.HasChildren || !expanded(row.Key))
				continue;
			children = current.Children;
			std::sort(children.begin(), children.end(), less);
			stack.insert(stack.end(), children.rbegin(), children.rend());
		}
		return rows;
	}

	std::vector<TimelineLane> BuildTimeline(const ProfileFrame& frame, const ProfileFrameSet& names)
	{
		std::vector<TimelineLane> lanes;
		for (const ProfileLane& lane : frame.Lanes)
		{
			TimelineLane& timeline = lanes.emplace_back();
			timeline.Name = names.GetThreadName(lane.Thread);
			timeline.Samples.reserve(lane.Samples.size());
			for (ProfileSample sample : lane.Samples)
			{
				sample.Begin -= frame.Begin;
				sample.End -= frame.Begin;
				timeline.Rows = std::max<uint16_t>(timeline.Rows, static_cast<uint16_t>(sample.Depth + 1));
				timeline.Samples.push_back(sample);
			}
		}
		if (frame.GpuState == ProfileGpuState::Complete && !frame.Gpu.empty())
		{
			TimelineLane& gpu = lanes.emplace_back();
			gpu.Name = "GPU";
			gpu.Gpu = true;
			gpu.Samples = LayOutGpuSamples(frame).Samples;
			for (const ProfileSample& sample : gpu.Samples)
				gpu.Rows = std::max<uint16_t>(gpu.Rows, static_cast<uint16_t>(sample.Depth + 1));
		}
		return lanes;
	}

	TimelineView FitTimeline(int64_t frameDuration)
	{
		return TimelineView{ 0.0, std::max<double>(static_cast<double>(frameDuration), MinimumViewNanoseconds) };
	}

	TimelineView ZoomTimeline(const TimelineView& view, double factor, double anchor, int64_t frameDuration)
	{
		if (!(factor > 0.0) || !std::isfinite(factor))
			return view;
		anchor = std::min(std::max(anchor, 0.0), 1.0);
		const double pivot = view.Start + anchor * view.Duration;
		TimelineView zoomed;
		zoomed.Duration = view.Duration / factor;
		zoomed.Start = pivot - anchor * zoomed.Duration;
		return Clamp(zoomed, frameDuration);
	}

	TimelineView PanTimeline(const TimelineView& view, double fraction, int64_t frameDuration)
	{
		if (!std::isfinite(fraction))
			return view;
		TimelineView moved = view;
		moved.Start += fraction * view.Duration;
		return Clamp(moved, frameDuration);
	}

	double TimelineTickStep(double nanosecondsPerPixel, float pixels)
	{
		const double target = std::max(nanosecondsPerPixel * static_cast<double>(pixels), 1000.0);
		for (double decade = 1000.0; decade < 1.0e15; decade *= 10.0)
		{
			for (const double multiple : { 1.0, 2.0, 5.0 })
			{
				if (decade * multiple >= target)
					return decade * multiple;
			}
		}
		return target;
	}

	std::string FormatDuration(double milliseconds)
	{
		if (milliseconds >= 1000.0)
			return fmt::format("{:.2f} s", milliseconds / 1000.0);
		if (milliseconds >= 0.1)
			return fmt::format("{:.2f} ms", milliseconds);
		return fmt::format("{:.0f} µs", milliseconds * 1000.0);
	}

	std::string FormatCounter(double value, ProfileCounterUnit unit)
	{
		switch (unit)
		{
			case ProfileCounterUnit::Bytes:
				if (value >= 1024.0 * 1024.0 * 1024.0)
					return fmt::format("{:.2f} GB", value / (1024.0 * 1024.0 * 1024.0));
				if (value >= 1024.0 * 1024.0)
					return fmt::format("{:.2f} MB", value / (1024.0 * 1024.0));
				if (value >= 1024.0)
					return fmt::format("{:.1f} KB", value / 1024.0);
				return fmt::format("{:.0f} B", value);
			case ProfileCounterUnit::Milliseconds:
				return FormatDuration(value);
			case ProfileCounterUnit::Count:
				break;
		}
		// Thousands separated by commas, whatever the machine's locale.
		const int64_t whole = static_cast<int64_t>(std::llround(value));
		const std::string digits = std::to_string(whole < 0 ? -whole : whole);
		std::string text;
		for (size_t index = 0; index < digits.size(); index++)
		{
			if (index > 0 && (digits.size() - index) % 3 == 0)
				text += ',';
			text += digits[index];
		}
		return whole < 0 ? "-" + text : text;
	}

}
