#include "mppch.h"
#include "ProfileAnalysis.h"

#include <map>

namespace Melaphyre {

	namespace {

		ProfileCategory CategoryOf(const ProfileFrameSet& tables, ProfileScopeId scope)
		{
			const ProfileScopeInfo* info = tables.FindScope(scope);
			return info ? info->Category : ProfileCategory::Other;
		}

		// A value per analysed frame, kept only for the frames that have one (the others are 0): memory follows
		// the samples, not scopes or entities times frames (a game spawning scripted projectiles over a long
		// capture has tens of thousands of entities, each alive for a few frames).
		struct SparseSeries
		{
			std::vector<std::pair<size_t, double>> Values; // (frame position, value), positions increasing

			void Add(size_t position, double value)
			{
				if (!Values.empty() && Values.back().first == position)
					Values.back().second += value;
				else
					Values.emplace_back(position, value);
			}

			ProfileValueStats Stats(size_t frames) const
			{
				std::vector<double> values;
				values.reserve(Values.size());
				for (const auto& entry : Values)
					values.push_back(entry.second);
				return ComputeValueStats(std::move(values), frames - std::min(frames, Values.size()));
			}
		};

		// Per-frame values of a scope while summarizing.
		struct ScopeAccumulator
		{
			SparseSeries Total; // milliseconds per analysed frame
			SparseSeries Self;
			uint64_t Calls = 0;
			uint32_t FramesRun = 0;
			uint64_t LastFrame = UINT64_MAX; // position of the last frame that ran it
		};

		struct GpuAccumulator
		{
			SparseSeries Time;
			uint64_t Calls = 0;
		};

		ProfileScopeStats MakeScopeStats(ProfileScopeId scope, const ScopeAccumulator& accumulator, size_t frames)
		{
			ProfileScopeStats stats;
			stats.Scope = scope;
			stats.Total = accumulator.Total.Stats(frames);
			stats.Self = accumulator.Self.Stats(frames);
			stats.Calls = accumulator.Calls;
			stats.FramesRun = accumulator.FramesRun;
			return stats;
		}

		std::string FormatMilliseconds(double milliseconds)
		{
			return fmt::format("{:.2f} ms", milliseconds);
		}

		// The verdict's times are medians; frames far slower than the typical one are named after it.
		std::string SpikeNote(const ProfileSummary& summary)
		{
			const double typical = summary.Cpu.P50;
			if (summary.Frames < 2 || summary.Cpu.Max <= typical * 2.0 || summary.Cpu.Max - typical < 1.0)
				return {};
			return fmt::format(" The slowest frame takes {} (spikes: compare p99 and max with p50).", FormatMilliseconds(summary.Cpu.Max));
		}

		ProfileVerdict Judge(const ProfileSummary& summary, const ProfileGpuInfo& gpu)
		{
			ProfileVerdict verdict;
			if (summary.Frames == 0)
			{
				verdict.Explanation = "No frames were recorded.";
				return verdict;
			}
			// Medians: one slow frame (a first frame creating pipelines, a hitch) must not decide the verdict.
			const double busy = summary.CpuBusy.P50;
			const double frame = summary.Cpu.P50;
			if (summary.GpuFrames == 0)
			{
				std::string reason = gpu.Supported ? std::string("no frame rendered with GPU timings (headless, or nothing was drawn)") : (gpu.Reason.empty() ? std::string("GPU timings are not available") : gpu.Reason);
				verdict.Explanation = fmt::format("Unknown: {}. The main thread works {} per frame (frames take {}).", reason, FormatMilliseconds(busy), FormatMilliseconds(frame));
				verdict.Explanation += SpikeNote(summary);
				return verdict;
			}
			const double gpuTime = summary.Gpu.P50;
			// Within 10% the two sides are level: whichever improves first shortens the frame little.
			constexpr double Margin = 1.1;
			if (gpuTime > busy * Margin)
				verdict.Bound = ProfileBound::Gpu;
			else if (busy > gpuTime * Margin)
				verdict.Bound = ProfileBound::Cpu;
			else
				verdict.Bound = ProfileBound::Balanced;
			const double longer = std::max(busy, gpuTime);
			// Frames a quarter longer than the slower side needs: something else holds them back.
			verdict.Limited = frame > 0.0 && frame > 1.25 * longer;

			switch (verdict.Bound)
			{
				case ProfileBound::Gpu:
					verdict.Explanation = fmt::format("GPU-bound: the GPU needs {} per frame, the main thread {} (it waits {} per frame).", FormatMilliseconds(gpuTime), FormatMilliseconds(busy), FormatMilliseconds(summary.Wait.P50));
					break;
				case ProfileBound::Cpu:
					verdict.Explanation = fmt::format("CPU-bound: the main thread needs {} per frame, the GPU {}.", FormatMilliseconds(busy), FormatMilliseconds(gpuTime));
					break;
				case ProfileBound::Balanced:
					verdict.Explanation = fmt::format("Balanced: the main thread needs {} per frame and the GPU {}.", FormatMilliseconds(busy), FormatMilliseconds(gpuTime));
					break;
				case ProfileBound::Unknown:
					break;
			}
			if (verdict.Limited)
				verdict.Explanation += fmt::format(" Frames take {}, longer than either: VSync or a frame-rate cap holds them back.", FormatMilliseconds(frame));
			verdict.Explanation += SpikeNote(summary);
			return verdict;
		}

	}

	std::string_view ProfileBoundName(ProfileBound bound)
	{
		switch (bound)
		{
			case ProfileBound::Unknown: return "unknown";
			case ProfileBound::Cpu: return "cpu";
			case ProfileBound::Gpu: return "gpu";
			case ProfileBound::Balanced: return "balanced";
		}
		return "unknown";
	}

	void ComputeSelfTimes(const ProfileLane& lane, std::vector<int64_t>& self)
	{
		self.assign(lane.Samples.size(), 0);
		// The open ancestors of the current sample, by depth.
		std::vector<size_t> stack;
		for (size_t index = 0; index < lane.Samples.size(); index++)
		{
			const ProfileSample& sample = lane.Samples[index];
			self[index] = sample.GetDuration();
			stack.resize(std::min<size_t>(stack.size(), sample.Depth));
			if (!stack.empty())
				self[stack.back()] -= sample.GetDuration();
			stack.push_back(index);
		}
	}

	ProfileTree BuildProfileTree(const ProfileLane& lane)
	{
		ProfileTree tree;
		tree.Nodes.emplace_back();
		std::vector<int64_t> self;
		ComputeSelfTimes(lane, self);
		// The node of each open depth.
		std::vector<uint32_t> path = { 0 };
		for (size_t index = 0; index < lane.Samples.size(); index++)
		{
			const ProfileSample& sample = lane.Samples[index];
			path.resize(std::min<size_t>(path.size(), static_cast<size_t>(sample.Depth) + 1));
			const uint32_t parent = path.back();
			uint32_t node = 0;
			for (uint32_t child : tree.Nodes[parent].Children)
			{
				if (tree.Nodes[child].Scope == sample.Scope)
				{
					node = child;
					break;
				}
			}
			if (node == 0)
			{
				node = static_cast<uint32_t>(tree.Nodes.size());
				ProfileTreeNode created;
				created.Scope = sample.Scope;
				created.Parent = parent;
				created.Depth = static_cast<uint16_t>(path.size() - 1);
				tree.Nodes.push_back(std::move(created));
				tree.Nodes[parent].Children.push_back(node);
			}
			ProfileTreeNode& target = tree.Nodes[node];
			target.Calls++;
			target.Total += sample.GetDuration();
			target.Self += self[index];
			path.push_back(node);
		}
		return tree;
	}

	ProfileLane LayOutGpuSamples(const ProfileFrame& frame)
	{
		ProfileLane lane;
		// cursor[d]: where the next pass at depth d begins. A pass's first child begins with it.
		std::vector<int64_t> cursor(1, 0);
		for (const ProfileGpuSample& gpu : frame.Gpu)
		{
			const size_t depth = gpu.Depth;
			if (cursor.size() < depth + 1)
				cursor.resize(depth + 1, cursor.back());
			const int64_t begin = cursor[depth];
			const int64_t duration = std::max<int64_t>(gpu.Duration, 0);
			lane.Samples.push_back(ProfileSample{ begin, begin + duration, 0, gpu.Scope, gpu.Depth, ProfileSampleFlags::None });
			cursor.resize(depth + 2);
			cursor[depth] = begin + duration;
			cursor[depth + 1] = begin;
		}
		return lane;
	}

	ProfileTree BuildGpuTree(const ProfileFrame& frame)
	{
		return BuildProfileTree(LayOutGpuSamples(frame));
	}

	std::array<int64_t, ProfileCategoryCount> ComputeCategoryTimes(const ProfileFrame& frame, const ProfileFrameSet& tables)
	{
		std::array<int64_t, ProfileCategoryCount> times = {};
		const ProfileLane* lane = frame.GetMainLane();
		if (!lane)
			return times;
		std::vector<int64_t> self;
		ComputeSelfTimes(*lane, self);
		for (size_t index = 0; index < lane->Samples.size(); index++)
		{
			const ProfileSample& sample = lane->Samples[index];
			// Time inside a Wait scope is waiting, whatever is nested in it.
			times[static_cast<size_t>(CategoryOf(tables, sample.Scope))] += std::max<int64_t>(self[index], 0);
		}
		return times;
	}

	std::array<int64_t, ProfileCategoryCount> ComputeGpuCategoryTimes(const ProfileFrame& frame, const ProfileFrameSet& tables)
	{
		std::array<int64_t, ProfileCategoryCount> times = {};
		if (frame.GpuState != ProfileGpuState::Complete)
			return times;
		const ProfileTree tree = BuildGpuTree(frame);
		for (size_t index = 1; index < tree.Nodes.size(); index++)
			times[static_cast<size_t>(CategoryOf(tables, tree.Nodes[index].Scope))] += std::max<int64_t>(tree.Nodes[index].Self, 0);
		return times;
	}

	int64_t ComputeWaitTime(const ProfileFrame& frame, const ProfileFrameSet& tables)
	{
		const ProfileLane* lane = frame.GetMainLane();
		if (!lane)
			return 0;
		int64_t wait = 0;
		uint16_t waitDepth = UINT16_MAX; // the depth of the open Wait scope, if any
		for (const ProfileSample& sample : lane->Samples)
		{
			if (sample.Depth <= waitDepth)
				waitDepth = UINT16_MAX;
			if (waitDepth != UINT16_MAX)
				continue;
			if (CategoryOf(tables, sample.Scope) == ProfileCategory::Wait)
			{
				wait += sample.GetDuration();
				waitDepth = sample.Depth;
			}
		}
		return wait;
	}

	ProfileValueStats ComputeValueStats(std::vector<double> values, size_t zeros)
	{
		ProfileValueStats stats;
		const size_t total = values.size() + zeros;
		if (total == 0)
			return stats;
		std::sort(values.begin(), values.end());
		stats.Count = static_cast<uint32_t>(std::min<size_t>(total, UINT32_MAX));
		double sum = 0.0;
		for (double value : values)
			sum += value;
		stats.Average = sum / static_cast<double>(total);
		// The i-th of the values with the zeros in their sorted place (after the negative values).
		const size_t negatives = static_cast<size_t>(std::lower_bound(values.begin(), values.end(), 0.0) - values.begin());
		auto at = [&](size_t index) {
			if (index < negatives)
				return values[index];
			if (index < negatives + zeros)
				return 0.0;
			return values[index - zeros];
		};
		// Nearest rank: the smallest value with at least `percent` of the values at or below it.
		auto percentile = [&](double percent) {
			const double rank = std::ceil(percent / 100.0 * static_cast<double>(total));
			return at(rank < 1.0 ? 0 : std::min(total - 1, static_cast<size_t>(rank) - 1));
		};
		stats.Min = at(0);
		stats.Max = at(total - 1);
		stats.P50 = percentile(50.0);
		stats.P95 = percentile(95.0);
		stats.P99 = percentile(99.0);
		return stats;
	}

	ProfileSummary SummarizeProfile(const ProfileFrameSet& frames, size_t first, size_t count, const ProfileSummaryOptions& options)
	{
		ProfileSummary summary;
		first = std::min(first, frames.GetFrameCount());
		count = std::min(count, frames.GetFrameCount() - first);
		summary.Frames = static_cast<uint32_t>(count);
		if (count == 0)
		{
			summary.Verdict = Judge(summary, frames.GetGpuInfo());
			return summary;
		}
		summary.FirstFrame = frames.GetFrame(first).Index;
		summary.LastFrame = frames.GetFrame(first + count - 1).Index;

		std::vector<double> cpu, wait, busy, gpu;
		std::unordered_map<ProfileScopeId, ScopeAccumulator> scopes;
		// GPU passes in the order they first appear (the order the GPU ran them), found by path.
		std::vector<std::pair<std::vector<ProfileScopeId>, GpuAccumulator>> passes;
		std::map<std::vector<ProfileScopeId>, size_t> passIndices;
		const std::vector<ProfileCounterInfo> counterInfos = frames.GetCounters();
		std::vector<std::vector<double>> counterValues(counterInfos.size());
		std::vector<double> counterLast(counterInfos.size(), 0.0);
		std::array<double, ProfileCategoryCount> categories = {};
		std::vector<int64_t> self;
		// Scopes open on the current path, to count recursion once in totals.
		std::unordered_map<ProfileScopeId, uint32_t> openCounts;

		for (size_t position = 0; position < count; position++)
		{
			const ProfileFrame& frame = frames.GetFrame(first + position);
			const double frameTime = ProfileToMilliseconds(frame.GetDuration());
			const double waitTime = ProfileToMilliseconds(ComputeWaitTime(frame, frames));
			cpu.push_back(frameTime);
			wait.push_back(waitTime);
			busy.push_back(std::max(frameTime - waitTime, 0.0));
			if ((frame.Flags & ProfileFrameFlags::Truncated) != 0)
				summary.TruncatedFrames++;
			const std::array<int64_t, ProfileCategoryCount> frameCategories = ComputeCategoryTimes(frame, frames);
			for (size_t category = 0; category < ProfileCategoryCount; category++)
				categories[category] += ProfileToMilliseconds(frameCategories[category]);

			for (size_t laneIndex = 0; laneIndex < frame.Lanes.size(); laneIndex++)
			{
				if (options.MainThreadOnly && laneIndex > 0)
					break;
				const ProfileLane& lane = frame.Lanes[laneIndex];
				ComputeSelfTimes(lane, self);
				openCounts.clear();
				std::vector<ProfileScopeId> path;
				for (size_t index = 0; index < lane.Samples.size(); index++)
				{
					const ProfileSample& sample = lane.Samples[index];
					while (path.size() > sample.Depth)
					{
						openCounts[path.back()]--;
						path.pop_back();
					}
					ScopeAccumulator& accumulator = scopes[sample.Scope];
					if (openCounts[sample.Scope] == 0)
						accumulator.Total.Add(position, ProfileToMilliseconds(sample.GetDuration()));
					accumulator.Self.Add(position, ProfileToMilliseconds(std::max<int64_t>(self[index], 0)));
					accumulator.Calls++;
					if (accumulator.LastFrame != position)
					{
						accumulator.LastFrame = position;
						accumulator.FramesRun++;
					}
					openCounts[sample.Scope]++;
					path.push_back(sample.Scope);
				}
			}

			if (frame.GpuState == ProfileGpuState::Complete)
			{
				summary.GpuFrames++;
				gpu.push_back(ProfileToMilliseconds(frame.GetGpuTime().value_or(0)));
				const ProfileTree tree = BuildGpuTree(frame);
				for (size_t node = 1; node < tree.Nodes.size(); node++)
				{
					std::vector<ProfileScopeId> path;
					for (uint32_t ancestor = static_cast<uint32_t>(node); ancestor != 0; ancestor = tree.Nodes[ancestor].Parent)
						path.insert(path.begin(), tree.Nodes[ancestor].Scope);
					const auto [found, inserted] = passIndices.try_emplace(path, passes.size());
					if (inserted)
						passes.emplace_back(path, GpuAccumulator());
					GpuAccumulator& pass = passes[found->second].second;
					pass.Time.Add(summary.GpuFrames - 1, ProfileToMilliseconds(tree.Nodes[node].Total));
					pass.Calls += tree.Nodes[node].Calls;
				}
			}
			else if (frame.GpuState == ProfileGpuState::Pending)
			{
				summary.GpuPendingFrames++;
			}

			for (size_t counter = 0; counter < counterInfos.size() && counter < frame.Counters.size(); counter++)
			{
				if (!IsProfileCounterSet(frame.Counters[counter]))
					continue;
				counterValues[counter].push_back(frame.Counters[counter]);
				counterLast[counter] = frame.Counters[counter];
			}
		}

		summary.Cpu = ComputeValueStats(cpu);
		summary.Wait = ComputeValueStats(wait);
		summary.CpuBusy = ComputeValueStats(busy);
		summary.Gpu = ComputeValueStats(gpu);
		for (size_t category = 0; category < ProfileCategoryCount; category++)
			summary.Categories[category] = categories[category] / static_cast<double>(count);

		std::vector<ProfileScopeStats> all;
		all.reserve(scopes.size());
		for (const auto& [scope, accumulator] : scopes)
		{
			if (scope == FrameScopeId)
				continue;
			all.push_back(MakeScopeStats(scope, accumulator, count));
		}
		// Ties broken by scope id: the same frames always give the same list.
		auto bySelf = [](const ProfileScopeStats& a, const ProfileScopeStats& b) {
			return a.Self.Average != b.Self.Average ? a.Self.Average > b.Self.Average : a.Scope < b.Scope;
		};
		auto byTotal = [](const ProfileScopeStats& a, const ProfileScopeStats& b) {
			return a.Total.Average != b.Total.Average ? a.Total.Average > b.Total.Average : a.Scope < b.Scope;
		};
		const size_t top = options.TopScopes == 0 ? all.size() : std::min<size_t>(options.TopScopes, all.size());
		summary.SlowestBySelf = all;
		std::sort(summary.SlowestBySelf.begin(), summary.SlowestBySelf.end(), bySelf);
		summary.SlowestBySelf.resize(top);
		summary.SlowestByTotal = std::move(all);
		std::sort(summary.SlowestByTotal.begin(), summary.SlowestByTotal.end(), byTotal);
		summary.SlowestByTotal.resize(top);

		for (const auto& [path, pass] : passes)
			summary.GpuPasses.push_back(ProfileGpuPassStats{ path, pass.Time.Stats(summary.GpuFrames), pass.Calls });

		for (size_t counter = 0; counter < counterInfos.size(); counter++)
		{
			if (counterValues[counter].empty())
				continue;
			summary.Counters.push_back(ProfileCounterStats{ static_cast<ProfileCounterId>(counter), ComputeValueStats(counterValues[counter]), counterLast[counter] });
		}
		summary.Verdict = Judge(summary, frames.GetGpuInfo());
		return summary;
	}

	std::string_view ProfileScriptCallbackName(std::string_view scopeName)
	{
		const size_t dot = scopeName.rfind('.');
		return dot == std::string_view::npos ? scopeName : scopeName.substr(dot + 1);
	}

	ProfileScriptSummary SummarizeScripts(const ProfileFrameSet& frames, size_t first, size_t count, uint32_t top)
	{
		ProfileScriptSummary summary;
		first = std::min(first, frames.GetFrameCount());
		count = std::min(count, frames.GetFrameCount() - first);
		summary.Frames = static_cast<uint32_t>(count);
		if (count == 0)
			return summary;

		struct Accumulator
		{
			SparseSeries Total;
			double Self = 0.0;
			uint64_t Calls = 0;
			std::map<std::string, std::pair<double, uint64_t>> Callbacks;
			std::unordered_set<uint64_t> Entities;
		};
		// Keyed by (script, entity) and by script; ordered maps keep the output deterministic.
		std::map<std::pair<std::string, uint64_t>, Accumulator> instances;
		std::map<std::string, Accumulator> scripts;
		std::vector<int64_t> self;

		for (size_t position = 0; position < count; position++)
		{
			const ProfileFrame& frame = frames.GetFrame(first + position);
			for (const ProfileLane& lane : frame.Lanes)
			{
				ComputeSelfTimes(lane, self);
				// The script samples open on the current path: a script that calls another (SendMessage)
				// counts the other inside its own total, but the same script is not counted twice.
				std::vector<std::pair<uint16_t, const std::string*>> open;
				for (size_t index = 0; index < lane.Samples.size(); index++)
				{
					const ProfileSample& sample = lane.Samples[index];
					while (!open.empty() && open.back().first >= sample.Depth)
						open.pop_back();
					const ProfileScopeInfo* info = frames.FindScope(sample.Scope);
					if (!info || info->Kind != ProfileScopeKind::Script)
						continue;
					const bool nestedInSame = std::any_of(open.begin(), open.end(), [&](const auto& entry) { return *entry.second == info->Source; });
					const double duration = ProfileToMilliseconds(sample.GetDuration());
					const double selfTime = ProfileToMilliseconds(std::max<int64_t>(self[index], 0));
					const std::string callback(ProfileScriptCallbackName(info->Name));

					Accumulator& instance = instances[{ info->Source, sample.Context }];
					Accumulator& script = scripts[info->Source];
					for (Accumulator* accumulator : { &instance, &script })
					{
						if (!nestedInSame)
							accumulator->Total.Add(position, duration);
						accumulator->Self += selfTime;
						accumulator->Calls++;
						std::pair<double, uint64_t>& perCallback = accumulator->Callbacks[callback];
						if (!nestedInSame)
							perCallback.first += duration;
						perCallback.second++;
					}
					script.Entities.insert(sample.Context);
					open.emplace_back(sample.Depth, &info->Source);
				}
			}
		}

		auto finish = [&](const std::string& path, uint64_t entity, Accumulator& accumulator) {
			ProfileScriptStats stats;
			stats.Script = path;
			stats.Entity = entity;
			if (entity != 0)
				stats.EntityName = frames.GetContextName(entity);
			stats.Total = accumulator.Total.Stats(count);
			stats.SelfAverage = accumulator.Self / static_cast<double>(count);
			stats.Calls = accumulator.Calls;
			stats.Entities = static_cast<uint32_t>(accumulator.Entities.size());
			for (const auto& [callback, values] : accumulator.Callbacks)
				stats.Callbacks.push_back(ProfileScriptCallbackStats{ callback, values.first / static_cast<double>(count), values.second });
			std::stable_sort(stats.Callbacks.begin(), stats.Callbacks.end(), [](const ProfileScriptCallbackStats& a, const ProfileScriptCallbackStats& b) { return a.TotalAverage > b.TotalAverage; });
			return stats;
		};
		for (auto& [key, accumulator] : instances)
			summary.Instances.push_back(finish(key.first, key.second, accumulator));
		for (auto& [path, accumulator] : scripts)
			summary.Scripts.push_back(finish(path, 0, accumulator));
		auto slowest = [](const ProfileScriptStats& a, const ProfileScriptStats& b) { return a.Total.Average > b.Total.Average; };
		std::stable_sort(summary.Instances.begin(), summary.Instances.end(), slowest);
		std::stable_sort(summary.Scripts.begin(), summary.Scripts.end(), slowest);
		if (top > 0)
		{
			summary.Instances.resize(std::min<size_t>(summary.Instances.size(), top));
			summary.Scripts.resize(std::min<size_t>(summary.Scripts.size(), top));
		}
		return summary;
	}

}
