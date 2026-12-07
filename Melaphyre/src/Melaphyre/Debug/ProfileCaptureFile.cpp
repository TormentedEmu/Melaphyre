#include "mppch.h"
#include "ProfileCaptureFile.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Debug/ProfileAnalysis.h"
#include "Melaphyre/Debug/Profiler.h"

#include <nlohmann/json.hpp>
#include <zstd.h>

#include <charconv>
#include <system_error>

namespace Melaphyre {

	namespace {

		using Json = nlohmann::json;

		// The format nests five levels (document, frames, frame, lanes, lane); anything deeper is not a
		// capture, and the depth pre-scan keeps hostile files from building deep documents.
		constexpr uint32_t MaxJsonDepth = 8;
		constexpr uint32_t MaxThreads = 65536;
		constexpr uint32_t MaxScopes = 4 * 1024 * 1024;
		constexpr uint32_t MaxCounters = 65536;
		constexpr uint32_t MaxContexts = 16 * 1024 * 1024;
		constexpr size_t SampleFields = 6;    // scope, begin, end, depth, flags, context
		constexpr size_t GpuSampleFields = 3; // scope, depth, duration
		constexpr uint8_t ZstdMagic[4] = { 0x28, 0xB5, 0x2F, 0xFD };
		constexpr uint64_t ContainerWeight = 4;

		// |a - b| <= limit without overflowing.
		bool Within(int64_t a, int64_t b, int64_t limit)
		{
			return std::abs(static_cast<double>(a) - static_cast<double>(b)) <= static_cast<double>(limit);
		}

		// One lane's samples: pre-order, each child inside its parent and after its previous sibling.
		Result<void> ValidateLane(const ProfileLane& lane, std::string_view path, size_t scopes, int64_t base)
		{
			// The open ancestors (index into the lane) and the end of the last sample closed at each depth.
			std::vector<size_t> ancestors;
			std::vector<int64_t> siblingEnd;
			for (size_t index = 0; index < lane.Samples.size(); index++)
			{
				const ProfileSample& sample = lane.Samples[index];
				auto samplePath = [&] { return fmt::format("{}.Samples[{}]", path, index); };
				if (sample.Scope >= scopes)
					return Error("'{}' names scope {}, which the table does not have", samplePath(), sample.Scope);
				if (!Within(sample.Begin, base, ProfileCaptureFile::MaxTime) || !Within(sample.End, base, ProfileCaptureFile::MaxTime))
					return Error("'{}' has a time out of range", samplePath());
				if (sample.End < sample.Begin)
					return Error("'{}' ends before it begins", samplePath());
				if (sample.Depth > ancestors.size() || sample.Depth > Profiler::MaxDepth)
					return Error("'{}' has depth {}, which does not nest under the samples before it", samplePath(), sample.Depth);
				ancestors.resize(sample.Depth);
				siblingEnd.resize(static_cast<size_t>(sample.Depth) + 1, std::numeric_limits<int64_t>::min());
				if (!ancestors.empty())
				{
					const ProfileSample& parent = lane.Samples[ancestors.back()];
					if (sample.Begin < parent.Begin || sample.End > parent.End)
						return Error("'{}' is not inside the sample it nests under", samplePath());
				}
				if (sample.Begin < siblingEnd[sample.Depth])
					return Error("'{}' begins before the sample before it at its depth ends", samplePath());
				siblingEnd[sample.Depth] = sample.End;
				ancestors.push_back(index);
				// Its children start a new run of siblings.
				siblingEnd.resize(static_cast<size_t>(sample.Depth) + 1);
			}
			return {};
		}

		std::string Quote(std::string_view text)
		{
			// Names are user data: invalid UTF-8 is replaced rather than written broken.
			return Json(std::string(text)).dump(-1, ' ', false, Json::error_handler_t::replace);
		}

		void AppendNumber(std::string& out, double value)
		{
			if (!std::isfinite(value))
			{
				out += "null";
				return;
			}
			fmt::format_to(std::back_inserter(out), "{}", value);
		}

		bool ExceedsDepth(std::string_view text, uint32_t maxDepth)
		{
			uint32_t depth = 0;
			bool inString = false;
			bool escaped = false;
			for (char character : text)
			{
				if (inString)
				{
					if (escaped)
						escaped = false;
					else if (character == '\\')
						escaped = true;
					else if (character == '"')
						inString = false;
					continue;
				}
				if (character == '"')
					inString = true;
				else if (character == '[' || character == '{')
				{
					if (++depth > maxDepth)
						return true;
				}
				else if ((character == ']' || character == '}') && depth > 0)
					depth--;
			}
			return false;
		}

		// --- Reading ---------------------------------------------------------------------------------------

		const Json* Member(const Json& object, std::string_view key)
		{
			const auto it = object.find(key);
			return it == object.end() ? nullptr : &*it;
		}

		Result<const Json*> Require(const Json& object, std::string_view key, std::string_view path, bool (Json::*check)() const noexcept, std::string_view what)
		{
			const Json* value = Member(object, key);
			if (!value || !(value->*check)())
				return Error("'{}' is missing or not {}", path, what);
			return value;
		}

		Result<std::string> RequireString(const Json& object, std::string_view key, std::string_view path)
		{
			Result<const Json*> value = Require(object, key, path, &Json::is_string, "a string");
			if (!value)
				return Error(value.GetError());
			return (*value)->get<std::string>();
		}

		Result<int64_t> ToInteger(const Json& value, std::string_view path)
		{
			if (value.is_number_unsigned())
			{
				const uint64_t number = value.get<uint64_t>();
				if (number > static_cast<uint64_t>(INT64_MAX))
					return Error("'{}' is out of range", path);
				return static_cast<int64_t>(number);
			}
			if (value.is_number_integer())
				return value.get<int64_t>();
			return Error("'{}' is not an integer", path);
		}

		Result<uint64_t> ToCount(const Json& value, std::string_view path, uint64_t max)
		{
			Result<int64_t> number = ToInteger(value, path);
			if (!number)
				return Error(number.GetError());
			if (*number < 0 || static_cast<uint64_t>(*number) > max)
				return Error("'{}' is out of range ({})", path, *number);
			return static_cast<uint64_t>(*number);
		}

		Result<void> ReadTables(const Json& root, ProfileCapture& capture)
		{
			Result<const Json*> scopes = Require(root, "Scopes", "Scopes", &Json::is_array, "an array");
			if (!scopes)
				return Error(scopes.GetError());
			if ((*scopes)->size() > MaxScopes)
				return Error("'Scopes' has more than {} entries", MaxScopes);
			for (size_t index = 0; index < (*scopes)->size(); index++)
			{
				const Json& entry = (**scopes)[index];
				const std::string path = fmt::format("Scopes[{}]", index);
				if (!entry.is_array() || entry.size() != 4 || !entry[0].is_string() || !entry[1].is_string() || !entry[2].is_string() || !entry[3].is_string())
					return Error("'{}' is not [name, category, kind, source]", path);
				const std::optional<ProfileCategory> category = ProfileCategoryFromName(entry[1].get_ref<const std::string&>());
				const std::optional<ProfileScopeKind> kind = ProfileScopeKindFromName(entry[2].get_ref<const std::string&>());
				if (!category)
					return Error("'{}' has an unknown category '{}'", path, entry[1].get_ref<const std::string&>());
				if (!kind)
					return Error("'{}' has an unknown kind '{}'", path, entry[2].get_ref<const std::string&>());
				capture.Scopes.push_back(ProfileScopeInfo{ entry[0].get<std::string>(), *category, *kind, entry[3].get<std::string>() });
			}
			if (capture.Scopes.empty())
				return Error("'Scopes' is empty (it starts with the frame scope)");

			Result<const Json*> threads = Require(root, "Threads", "Threads", &Json::is_array, "an array");
			if (!threads)
				return Error(threads.GetError());
			if ((*threads)->size() > MaxThreads)
				return Error("'Threads' has more than {} entries", MaxThreads);
			for (size_t index = 0; index < (*threads)->size(); index++)
			{
				const Json& name = (**threads)[index];
				if (!name.is_string())
					return Error("'Threads[{}]' is not a string", index);
				capture.Threads.push_back(name.get<std::string>());
			}

			Result<const Json*> counters = Require(root, "Counters", "Counters", &Json::is_array, "an array");
			if (!counters)
				return Error(counters.GetError());
			if ((*counters)->size() > MaxCounters)
				return Error("'Counters' has more than {} entries", MaxCounters);
			for (size_t index = 0; index < (*counters)->size(); index++)
			{
				const Json& entry = (**counters)[index];
				const std::string path = fmt::format("Counters[{}]", index);
				if (!entry.is_array() || entry.size() != 3 || !entry[0].is_string() || !entry[1].is_string() || !entry[2].is_string())
					return Error("'{}' is not [name, unit, category]", path);
				const std::optional<ProfileCounterUnit> unit = ProfileCounterUnitFromName(entry[1].get_ref<const std::string&>());
				const std::optional<ProfileCategory> category = ProfileCategoryFromName(entry[2].get_ref<const std::string&>());
				if (!unit || !category)
					return Error("'{}' has an unknown unit or category", path);
				capture.CounterInfos.push_back(ProfileCounterInfo{ entry[0].get<std::string>(), *unit, *category });
			}
			return {};
		}

		// Reads Contexts into the capture and `ids` (1-based sample context index → UUID).
		Result<void> ReadContexts(const Json& root, ProfileCapture& capture, std::vector<uint64_t>& ids)
		{
			Result<const Json*> contexts = Require(root, "Contexts", "Contexts", &Json::is_array, "an array");
			if (!contexts)
				return Error(contexts.GetError());
			if ((*contexts)->size() > MaxContexts)
				return Error("'Contexts' has more than {} entries", MaxContexts);
			ids.assign(1, 0);
			for (size_t index = 0; index < (*contexts)->size(); index++)
			{
				const Json& entry = (**contexts)[index];
				if (!entry.is_array() || entry.size() != 2 || !entry[0].is_string() || !entry[1].is_string())
					return Error("'Contexts[{}]' is not [id, name]", index);
				const std::string& text = entry[0].get_ref<const std::string&>();
				uint64_t id = 0;
				const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
				if (error != std::errc() || end != text.data() + text.size() || id == 0)
					return Error("'Contexts[{}]' has an invalid id '{}'", index, text);
				capture.ContextNames[id] = entry[1].get<std::string>();
				ids.push_back(id);
			}
			return {};
		}

		Result<void> ReadSamples(const Json& lane, std::string_view path, const ProfileCapture& capture, const std::vector<uint64_t>& contexts, int64_t base, ProfileLane& out, uint64_t& budget)
		{
			Result<const Json*> samples = Require(lane, "Samples", fmt::format("{}.Samples", path), &Json::is_array, "an array");
			if (!samples)
				return Error(samples.GetError());
			const Json& values = **samples;
			if (values.size() % SampleFields != 0)
				return Error("'{}.Samples' does not hold whole samples of {} numbers", path, SampleFields);
			const size_t count = values.size() / SampleFields;
			if (count > budget)
				return Error("the capture has more than {} samples", ProfileCaptureFile::MaxSamples);
			budget -= count;
			out.Samples.reserve(count);
			for (size_t index = 0; index < count; index++)
			{
				// Messages name the sample; the text is only built for them.
				auto samplePath = [&] { return fmt::format("{}.Samples[{}]", path, index); };
				int64_t fields[SampleFields] = {};
				for (size_t field = 0; field < SampleFields; field++)
				{
					const Json& value = values[index * SampleFields + field];
					if (value.is_number_integer() && !(value.is_number_unsigned() && value.get<uint64_t>() > static_cast<uint64_t>(INT64_MAX)))
						fields[field] = value.get<int64_t>();
					else
						return Error("'{}' is not six integers", samplePath());
				}
				const int64_t scope = fields[0];
				const int64_t depth = fields[3];
				const int64_t flags = fields[4];
				const int64_t context = fields[5];
				if (scope < 0 || static_cast<uint64_t>(scope) >= capture.Scopes.size())
					return Error("'{}' names scope {}, which the table does not have", samplePath(), scope);
				// Bounded before the time base is added (Validate checks the times against each other).
				if (fields[1] < -ProfileCaptureFile::MaxTime || fields[1] > ProfileCaptureFile::MaxTime || fields[2] < -ProfileCaptureFile::MaxTime || fields[2] > ProfileCaptureFile::MaxTime)
					return Error("'{}' has a time out of range", samplePath());
				if (depth < 0 || depth > Profiler::MaxDepth)
					return Error("'{}' has depth {}, which does not nest under the samples before it", samplePath(), depth);
				if (flags < 0 || flags > (ProfileSampleFlags::Continued | ProfileSampleFlags::Open))
					return Error("'{}' has unknown flags {}", samplePath(), flags);
				if (context < 0 || static_cast<uint64_t>(context) >= contexts.size())
					return Error("'{}' names context {}, which the table does not have", samplePath(), context);
				out.Samples.push_back(ProfileSample{ fields[1] + base, fields[2] + base, contexts[static_cast<size_t>(context)], static_cast<ProfileScopeId>(scope), static_cast<uint16_t>(depth), static_cast<uint16_t>(flags) });
			}
			return {};
		}

		Result<void> ReadGpu(const Json& frame, std::string_view path, const ProfileCapture& capture, ProfileFrame& out, uint64_t& budget)
		{
			Result<std::string> state = RequireString(frame, "GpuState", fmt::format("{}.GpuState", path));
			if (!state)
				return Error(state.GetError());
			const std::optional<ProfileGpuState> gpuState = ProfileGpuStateFromName(*state);
			if (!gpuState)
				return Error("'{}.GpuState' is unknown: '{}'", path, *state);
			out.GpuState = *gpuState;
			Result<const Json*> gpu = Require(frame, "Gpu", fmt::format("{}.Gpu", path), &Json::is_array, "an array");
			if (!gpu)
				return Error(gpu.GetError());
			const Json& values = **gpu;
			if (values.size() % GpuSampleFields != 0)
				return Error("'{}.Gpu' does not hold whole passes of {} numbers", path, GpuSampleFields);
			const size_t count = values.size() / GpuSampleFields;
			if (count > budget)
				return Error("the capture has more than {} samples and GPU passes", ProfileCaptureFile::MaxSamples);
			budget -= count;
			out.Gpu.reserve(count);
			for (size_t index = 0; index < count; index++)
			{
				const std::string passPath = fmt::format("{}.Gpu[{}]", path, index);
				Result<uint64_t> scope = ToCount(values[index * GpuSampleFields], passPath, capture.Scopes.size() - 1);
				Result<uint64_t> depth = ToCount(values[index * GpuSampleFields + 1], passPath, Profiler::MaxDepth);
				Result<uint64_t> duration = ToCount(values[index * GpuSampleFields + 2], passPath, static_cast<uint64_t>(ProfileCaptureFile::MaxGpuDuration));
				if (!scope || !depth || !duration)
					return Error("'{}' is not [scope, depth, duration] within range", passPath);
				out.Gpu.push_back(ProfileGpuSample{ static_cast<int64_t>(*duration), static_cast<ProfileScopeId>(*scope), static_cast<uint16_t>(*depth) });
			}
			return {};
		}

		Result<void> ReadFrames(const Json& root, ProfileCapture& capture, const std::vector<uint64_t>& contexts)
		{
			Result<const Json*> frames = Require(root, "Frames", "Frames", &Json::is_array, "an array");
			if (!frames)
				return Error(frames.GetError());
			if ((*frames)->size() > Profiler::MaxCaptureFrames)
				return Error("'Frames' has more than {} frames", Profiler::MaxCaptureFrames);
			Result<const Json*> frameCount = Require(root, "FrameCount", "FrameCount", &Json::is_number_integer, "an integer");
			if (!frameCount)
				return Error("{} (the file may be cut short)", frameCount.GetError());
			if ((*frameCount)->get<int64_t>() != static_cast<int64_t>((*frames)->size()))
				return Error("'FrameCount' says {} frames but the file has {} (the file is damaged)", (*frameCount)->get<int64_t>(), (*frames)->size());
			Result<const Json*> baseValue = Require(root, "TimeBase", "TimeBase", &Json::is_number_integer, "an integer");
			if (!baseValue)
				return Error(baseValue.GetError());
			Result<int64_t> baseNumber = ToInteger(**baseValue, "TimeBase");
			if (!baseNumber || *baseNumber < -ProfileCaptureFile::MaxTime || *baseNumber > ProfileCaptureFile::MaxTime)
				return Error("'TimeBase' is out of range");
			const int64_t base = *baseNumber;

			uint64_t budget = ProfileCaptureFile::MaxSamples;
			capture.Frames.reserve((*frames)->size());
			for (size_t index = 0; index < (*frames)->size(); index++)
			{
				const Json& frame = (**frames)[index];
				const std::string path = fmt::format("Frames[{}]", index);
				if (!frame.is_object())
					return Error("'{}' is not an object", path);
				ProfileFrame& out = capture.Frames.emplace_back();
				const Json* indexValue = Member(frame, "Index");
				const Json* begin = Member(frame, "Begin");
				const Json* end = Member(frame, "End");
				const Json* flags = Member(frame, "Flags");
				const Json* dropped = Member(frame, "DroppedScopes");
				if (!indexValue || !begin || !end || !flags || !dropped)
					return Error("'{}' lacks Index, Begin, End, Flags or DroppedScopes", path);
				Result<uint64_t> frameIndex = ToCount(*indexValue, path + ".Index", UINT64_MAX >> 1);
				Result<int64_t> frameBegin = ToInteger(*begin, path + ".Begin");
				Result<int64_t> frameEnd = ToInteger(*end, path + ".End");
				Result<uint64_t> frameFlags = ToCount(*flags, path + ".Flags", ProfileFrameFlags::Nested | ProfileFrameFlags::Truncated | ProfileFrameFlags::Game);
				Result<uint64_t> frameDropped = ToCount(*dropped, path + ".DroppedScopes", UINT32_MAX);
				if (!frameIndex || !frameBegin || !frameEnd || !frameFlags || !frameDropped)
					return Error("'{}' has an invalid Index, Begin, End, Flags or DroppedScopes", path);
				if (*frameBegin < -ProfileCaptureFile::MaxTime || *frameBegin > ProfileCaptureFile::MaxTime || *frameEnd < -ProfileCaptureFile::MaxTime || *frameEnd > ProfileCaptureFile::MaxTime)
					return Error("'{}' has a time out of range", path);
				out.Index = *frameIndex;
				out.Begin = *frameBegin + base;
				out.End = *frameEnd + base;
				out.Flags = static_cast<uint32_t>(*frameFlags);
				out.DroppedScopes = static_cast<uint32_t>(*frameDropped);

				Result<const Json*> lanes = Require(frame, "Lanes", path + ".Lanes", &Json::is_array, "an array");
				if (!lanes)
					return Error(lanes.GetError());
				for (size_t laneIndex = 0; laneIndex < (*lanes)->size(); laneIndex++)
				{
					const Json& lane = (**lanes)[laneIndex];
					const std::string lanePath = fmt::format("{}.Lanes[{}]", path, laneIndex);
					if (!lane.is_object())
						return Error("'{}' is not an object", lanePath);
					const Json* thread = Member(lane, "Thread");
					Result<uint64_t> threadIndex = thread ? ToCount(*thread, lanePath + ".Thread", capture.Threads.empty() ? 0 : capture.Threads.size() - 1) : Result<uint64_t>(Error("'{}.Thread' is missing", lanePath));
					if (!threadIndex || capture.Threads.empty())
						return Error("'{}.Thread' does not name a thread of the table", lanePath);
					ProfileLane& outLane = out.Lanes.emplace_back();
					outLane.Thread = static_cast<uint32_t>(*threadIndex);
					if (Result<void> read = ReadSamples(lane, lanePath, capture, contexts, base, outLane, budget); !read)
						return read;
				}
				if (Result<void> read = ReadGpu(frame, path, capture, out, budget); !read)
					return read;

				Result<const Json*> counters = Require(frame, "Counters", path + ".Counters", &Json::is_array, "an array");
				if (!counters)
					return Error(counters.GetError());
				if ((*counters)->size() > capture.CounterInfos.size())
					return Error("'{}.Counters' has more values than the counter table", path);
				for (size_t counter = 0; counter < (*counters)->size(); counter++)
				{
					const Json& value = (**counters)[counter];
					if (value.is_null())
						out.Counters.push_back(ProfileCounterNotSet);
					else if (value.is_number())
						out.Counters.push_back(value.get<double>());
					else
						return Error("'{}.Counters[{}]' is not a number or null", path, counter);
				}
			}
			return {};
		}

		// --- Chrome trace ------------------------------------------------------------------------------------

		constexpr uint32_t ChromeGpuThread = 1'000'000;

		double ToMicroseconds(int64_t nanoseconds, int64_t base)
		{
			return static_cast<double>(nanoseconds - base) / 1000.0;
		}

		void AppendChromeEvent(std::string& out, bool& first, std::string_view json)
		{
			if (!first)
				out += ",\n";
			first = false;
			out += json;
		}

	}

	std::string ProfileCaptureFile::ToJson(const ProfileCapture& capture)
	{
		const int64_t base = capture.Frames.empty() ? 0 : capture.Frames.front().Begin;
		std::string out;
		out.reserve(1024 + capture.Frames.size() * 4096);
		out += "{\n";
		fmt::format_to(std::back_inserter(out), "\"Format\": {},\n\"FileVersion\": {},\n", Quote(FormatName), FileVersion);
		fmt::format_to(std::back_inserter(out), "\"Application\": {},\n\"BuildIdentity\": {},\n", Quote(capture.Application), Quote(capture.BuildIdentity));
		fmt::format_to(std::back_inserter(out), "\"TimeUnit\": \"ns\",\n\"TimeBase\": {},\n", base);
		fmt::format_to(std::back_inserter(out), "\"Gpu\": {{\"Supported\": {}, \"Device\": {}, \"Reason\": {}}},\n", capture.Gpu.Supported ? "true" : "false", Quote(capture.Gpu.Device), Quote(capture.Gpu.Reason));

		out += "\"Scopes\": [";
		for (size_t index = 0; index < capture.Scopes.size(); index++)
		{
			const ProfileScopeInfo& scope = capture.Scopes[index];
			fmt::format_to(std::back_inserter(out), "{}\n  [{}, \"{}\", \"{}\", {}]", index == 0 ? "" : ",", Quote(scope.Name), ProfileCategoryName(scope.Category), ProfileScopeKindName(scope.Kind), Quote(scope.Source));
		}
		out += "],\n\"Threads\": [";
		for (size_t index = 0; index < capture.Threads.size(); index++)
			fmt::format_to(std::back_inserter(out), "{}{}", index == 0 ? "" : ", ", Quote(capture.Threads[index]));
		out += "],\n\"Counters\": [";
		for (size_t index = 0; index < capture.CounterInfos.size(); index++)
		{
			const ProfileCounterInfo& counter = capture.CounterInfos[index];
			fmt::format_to(std::back_inserter(out), "{}\n  [{}, \"{}\", \"{}\"]", index == 0 ? "" : ",", Quote(counter.Name), ProfileCounterUnitName(counter.Unit), ProfileCategoryName(counter.Category));
		}

		// Contexts are numbered from 1 in the order samples first use them (0: none).
		std::unordered_map<uint64_t, size_t> contextIndices;
		std::vector<uint64_t> contexts;
		for (const ProfileFrame& frame : capture.Frames)
		{
			for (const ProfileLane& lane : frame.Lanes)
			{
				for (const ProfileSample& sample : lane.Samples)
				{
					if (sample.Context != 0 && contextIndices.emplace(sample.Context, contexts.size() + 1).second)
						contexts.push_back(sample.Context);
				}
			}
		}
		out += "],\n\"Contexts\": [";
		for (size_t index = 0; index < contexts.size(); index++)
			fmt::format_to(std::back_inserter(out), "{}\n  [\"{}\", {}]", index == 0 ? "" : ",", contexts[index], Quote(capture.GetContextName(contexts[index])));

		out += "],\n\"Frames\": [";
		for (size_t frameIndex = 0; frameIndex < capture.Frames.size(); frameIndex++)
		{
			const ProfileFrame& frame = capture.Frames[frameIndex];
			fmt::format_to(std::back_inserter(out), "{}\n{{\"Index\": {}, \"Begin\": {}, \"End\": {}, \"Flags\": {}, \"DroppedScopes\": {},\n \"Lanes\": [", frameIndex == 0 ? "" : ",", frame.Index, frame.Begin - base,
				frame.End - base, frame.Flags, frame.DroppedScopes);
			for (size_t laneIndex = 0; laneIndex < frame.Lanes.size(); laneIndex++)
			{
				const ProfileLane& lane = frame.Lanes[laneIndex];
				fmt::format_to(std::back_inserter(out), "{}\n  {{\"Thread\": {}, \"Samples\": [", laneIndex == 0 ? "" : ",", lane.Thread);
				for (size_t index = 0; index < lane.Samples.size(); index++)
				{
					const ProfileSample& sample = lane.Samples[index];
					const size_t context = sample.Context == 0 ? 0 : contextIndices.at(sample.Context);
					fmt::format_to(std::back_inserter(out), "{}{},{},{},{},{},{}", index == 0 ? "" : ", ", sample.Scope, sample.Begin - base, sample.End - base, sample.Depth, sample.Flags, context);
				}
				out += "]}";
			}
			fmt::format_to(std::back_inserter(out), "],\n \"GpuState\": \"{}\", \"Gpu\": [", ProfileGpuStateName(frame.GpuState));
			for (size_t index = 0; index < frame.Gpu.size(); index++)
			{
				const ProfileGpuSample& pass = frame.Gpu[index];
				fmt::format_to(std::back_inserter(out), "{}{},{},{}", index == 0 ? "" : ", ", pass.Scope, pass.Depth, std::max<int64_t>(pass.Duration, 0));
			}
			out += "],\n \"Counters\": [";
			for (size_t index = 0; index < frame.Counters.size(); index++)
			{
				if (index > 0)
					out += ", ";
				AppendNumber(out, frame.Counters[index]);
			}
			out += "]}";
		}
		// Written last: a file cut short has no FrameCount (or a wrong one) and is refused.
		fmt::format_to(std::back_inserter(out), "],\n\"FrameCount\": {}\n}}\n", capture.Frames.size());
		return out;
	}

	Result<ProfileCapture> ProfileCaptureFile::FromJson(std::string_view text, uint64_t maxValues)
	{
		if (ExceedsDepth(text, MaxJsonDepth))
			return Error("the JSON nests deeper than a capture does ({} levels)", MaxJsonDepth);
		Json root;
		// Values past the budget are discarded as they are parsed (never built), then the file is refused.
		uint64_t values = 0;
		// An array or object costs its value and a heap container: it counts as ContainerWeight values.
		auto countValues = [&values, maxValues](int, Json::parse_event_t event, Json&) {
			if (event == Json::parse_event_t::value)
				values++;
			else if (event == Json::parse_event_t::object_start || event == Json::parse_event_t::array_start)
				values += ContainerWeight;
			return values <= maxValues;
		};
		try
		{
			root = Json::parse(text.begin(), text.end(), countValues);
		}
		catch (const Json::exception& exception)
		{
			return Error("it is not valid JSON: {}", exception.what());
		}
		if (values > maxValues)
			return Error("it holds more than {} values (a capture has at most {} samples)", maxValues, MaxSamples);
		if (!root.is_object())
			return Error("it is not a JSON object");
		Result<std::string> format = RequireString(root, "Format", "Format");
		if (!format || *format != FormatName)
			return Error("it is not a profiler capture ('Format' is not \"{}\")", FormatName);
		Result<const Json*> version = Require(root, "FileVersion", "FileVersion", &Json::is_number_integer, "an integer");
		if (!version)
			return Error(version.GetError());
		const int64_t fileVersion = (*version)->get<int64_t>();
		if (fileVersion < 1)
			return Error("'FileVersion' {} is invalid", fileVersion);
		if (fileVersion > static_cast<int64_t>(FileVersion))
			return Error("it was written by a newer engine (FileVersion {}; this one reads up to {})", fileVersion, FileVersion);

		ProfileCapture capture;
		Result<std::string> application = RequireString(root, "Application", "Application");
		Result<std::string> build = RequireString(root, "BuildIdentity", "BuildIdentity");
		if (!application || !build)
			return Error("'Application' or 'BuildIdentity' is missing or not a string");
		capture.Application = std::move(*application);
		capture.BuildIdentity = std::move(*build);
		Result<const Json*> gpu = Require(root, "Gpu", "Gpu", &Json::is_object, "an object");
		if (!gpu)
			return Error(gpu.GetError());
		const Json* supported = Member(**gpu, "Supported");
		Result<std::string> device = RequireString(**gpu, "Device", "Gpu.Device");
		Result<std::string> reason = RequireString(**gpu, "Reason", "Gpu.Reason");
		if (!supported || !supported->is_boolean() || !device || !reason)
			return Error("'Gpu' is not {Supported, Device, Reason}");
		capture.Gpu = ProfileGpuInfo{ supported->get<bool>(), std::move(*device), std::move(*reason) };

		if (Result<void> tables = ReadTables(root, capture); !tables)
			return Error(tables.GetError());
		std::vector<uint64_t> contexts;
		if (Result<void> read = ReadContexts(root, capture, contexts); !read)
			return Error(read.GetError());
		if (Result<void> frames = ReadFrames(root, capture, contexts); !frames)
			return Error(frames.GetError());
		if (Result<void> valid = Validate(capture); !valid)
			return Error(valid.GetError());
		return capture;
	}

	Result<void> ProfileCaptureFile::Validate(const ProfileCapture& capture)
	{
		if (capture.Frames.size() > Profiler::MaxCaptureFrames)
			return Error("it has more than {} frames", Profiler::MaxCaptureFrames);
		uint64_t samples = 0;
		for (const ProfileFrame& frame : capture.Frames)
		{
			samples += frame.Gpu.size();
			for (const ProfileLane& lane : frame.Lanes)
				samples += lane.Samples.size();
		}
		if (samples > MaxSamples)
			return Error("it has {} samples and GPU passes, more than a capture holds ({})", samples, MaxSamples);
		if (capture.Frames.empty())
			return {};
		const int64_t base = capture.Frames.front().Begin;
		for (size_t frameIndex = 0; frameIndex < capture.Frames.size(); frameIndex++)
		{
			const ProfileFrame& frame = capture.Frames[frameIndex];
			const std::string path = fmt::format("Frames[{}]", frameIndex);
			if (!Within(frame.Begin, base, MaxTime) || !Within(frame.End, base, MaxTime))
				return Error("'{}' has a time out of range", path);
			if (frame.End < frame.Begin)
				return Error("'{}' ends before it begins", path);
			for (size_t laneIndex = 0; laneIndex < frame.Lanes.size(); laneIndex++)
			{
				const ProfileLane& lane = frame.Lanes[laneIndex];
				const std::string lanePath = fmt::format("{}.Lanes[{}]", path, laneIndex);
				if (lane.Thread >= capture.Threads.size())
					return Error("'{}.Thread' does not name a thread of the table", lanePath);
				if (Result<void> valid = ValidateLane(lane, lanePath, capture.Scopes.size(), base); !valid)
					return valid;
			}
			uint16_t previousDepth = 0;
			for (size_t index = 0; index < frame.Gpu.size(); index++)
			{
				const ProfileGpuSample& pass = frame.Gpu[index];
				const std::string passPath = fmt::format("{}.Gpu[{}]", path, index);
				if (pass.Scope >= capture.Scopes.size() || pass.Duration < 0 || pass.Duration > MaxGpuDuration)
					return Error("'{}' is not [scope, depth, duration] within range", passPath);
				if ((index == 0 && pass.Depth != 0) || (index > 0 && pass.Depth > previousDepth + 1))
					return Error("'{}' has depth {}, which does not nest under the passes before it", passPath, pass.Depth);
				previousDepth = pass.Depth;
			}
			if (frame.Counters.size() > capture.CounterInfos.size())
				return Error("'{}.Counters' has more values than the counter table", path);
		}
		return {};
	}

	Result<std::vector<uint8_t>> ProfileCaptureFile::Encode(const ProfileCapture& capture, Compression compression)
	{
		// What the reader would refuse is not written.
		if (Result<void> valid = Validate(capture); !valid)
			return Error("the capture cannot be saved: {}", valid.GetError());
		const std::string json = ToJson(capture);
		if (json.size() > MaxFileBytes)
			return Error("the capture is larger than {} MiB as JSON: save fewer frames", MaxFileBytes / (1024 * 1024));
		const bool compress = compression == Compression::Always || (compression == Compression::Auto && json.size() > CompressThreshold);
		if (!compress)
			return std::vector<uint8_t>(json.begin(), json.end());
		std::vector<uint8_t> compressed(ZSTD_compressBound(json.size()));
		// Level 3 (zstd's default) shrinks sample arrays well and stays fast for large captures.
		const size_t size = ZSTD_compress(compressed.data(), compressed.size(), json.data(), json.size(), 3);
		if (ZSTD_isError(size))
			return Error("compressing the capture failed: {}", ZSTD_getErrorName(size));
		compressed.resize(size);
		return compressed;
	}

	bool ProfileCaptureFile::IsCompressed(std::span<const uint8_t> bytes)
	{
		return bytes.size() >= sizeof(ZstdMagic) && std::equal(std::begin(ZstdMagic), std::end(ZstdMagic), bytes.begin());
	}

	Result<ProfileCapture> ProfileCaptureFile::Decode(std::span<const uint8_t> bytes)
	{
		if (bytes.size() > MaxFileBytes)
			return Error("it is larger than {} MiB", MaxFileBytes / (1024 * 1024));
		if (IsCompressed(bytes))
		{
			const unsigned long long contentSize = ZSTD_getFrameContentSize(bytes.data(), bytes.size());
			if (contentSize == ZSTD_CONTENTSIZE_ERROR || contentSize == ZSTD_CONTENTSIZE_UNKNOWN)
				return Error("its compressed data is damaged");
			if (contentSize > MaxFileBytes)
				return Error("it decompresses to more than {} MiB", MaxFileBytes / (1024 * 1024));
			std::string json(static_cast<size_t>(contentSize), '\0');
			const size_t written = ZSTD_decompress(json.data(), json.size(), bytes.data(), bytes.size());
			if (ZSTD_isError(written) || written != json.size())
				return Error("its compressed data is damaged: {}", ZSTD_isError(written) ? ZSTD_getErrorName(written) : "it decompresses to another size");
			return FromJson(json);
		}
		return FromJson(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
	}

	Result<void> ProfileCaptureFile::Save(const ProfileCapture& capture, const std::filesystem::path& path, Compression compression)
	{
		Result<std::vector<uint8_t>> bytes = Encode(capture, compression);
		if (!bytes)
			return Error(bytes.GetError());
		if (path.has_parent_path())
		{
			if (Result<void> created = FileSystem::CreateDirectories(path.parent_path()); !created)
				return Error("cannot create the folder '{}': {}", FileSystem::ToUTF8(path.parent_path()), created.GetError());
		}
		if (Result<void> written = FileSystem::WriteBinaryAtomic(path, *bytes); !written)
			return Error("cannot write '{}': {}", FileSystem::ToUTF8(path), written.GetError());
		return {};
	}

	Result<ProfileCapture> ProfileCaptureFile::Load(const std::filesystem::path& path)
	{
		std::error_code error;
		const uintmax_t size = std::filesystem::file_size(path, error);
		if (error)
			return Error("cannot read '{}': {}", FileSystem::ToUTF8(path), error.message());
		if (size > MaxFileBytes)
			return Error("'{}' is larger than {} MiB", FileSystem::ToUTF8(path), MaxFileBytes / (1024 * 1024));
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(path);
		if (!bytes)
			return Error("cannot read '{}': {}", FileSystem::ToUTF8(path), bytes.GetError());
		Result<ProfileCapture> capture = Decode(std::span<const uint8_t>(bytes->Data(), static_cast<size_t>(bytes->Size())));
		if (!capture)
			return Error("'{}' is not a readable capture: {}", FileSystem::ToUTF8(path), capture.GetError());
		return capture;
	}

	std::string ProfileCaptureFile::ToChromeTrace(const ProfileCapture& capture)
	{
		const int64_t base = capture.Frames.empty() ? 0 : capture.Frames.front().Begin;
		std::string out;
		out.reserve(1024 + capture.Frames.size() * 8192);
		out += "{\"displayTimeUnit\": \"ms\",\n";
		fmt::format_to(std::back_inserter(out), "\"otherData\": {{\"application\": {}, \"build\": {}}},\n", Quote(capture.Application), Quote(capture.BuildIdentity));
		out += "\"traceEvents\": [\n";
		bool first = true;
		AppendChromeEvent(out, first, "{\"name\": \"process_name\", \"ph\": \"M\", \"pid\": 1, \"tid\": 0, \"args\": {\"name\": \"Melaphyre\"}}");
		for (size_t thread = 0; thread < capture.Threads.size(); thread++)
			AppendChromeEvent(out, first, fmt::format("{{\"name\": \"thread_name\", \"ph\": \"M\", \"pid\": 1, \"tid\": {}, \"args\": {{\"name\": {}}}}}", thread, Quote(capture.Threads[thread])));
		AppendChromeEvent(out, first, fmt::format("{{\"name\": \"thread_name\", \"ph\": \"M\", \"pid\": 1, \"tid\": {}, \"args\": {{\"name\": \"GPU (passes end to end)\"}}}}", ChromeGpuThread));

		std::vector<std::string> quotedNames(capture.Scopes.size());
		for (size_t scope = 0; scope < capture.Scopes.size(); scope++)
			quotedNames[scope] = Quote(capture.Scopes[scope].Name);

		for (const ProfileFrame& frame : capture.Frames)
		{
			for (const ProfileLane& lane : frame.Lanes)
			{
				for (const ProfileSample& sample : lane.Samples)
				{
					const ProfileScopeInfo* info = capture.FindScope(sample.Scope);
					const std::string_view category = info ? ProfileCategoryName(info->Category) : std::string_view("Other");
					std::string args;
					if (sample.Scope == FrameScopeId && sample.Depth == 0)
						args = fmt::format(", \"args\": {{\"frame\": {}}}", frame.Index);
					else if (info && info->Kind == ProfileScopeKind::Script)
						args = fmt::format(", \"args\": {{\"script\": {}, \"entity\": {}}}", Quote(info->Source), Quote(capture.GetContextName(sample.Context)));
					AppendChromeEvent(out, first,
						fmt::format("{{\"name\": {}, \"cat\": \"{}\", \"ph\": \"X\", \"pid\": 1, \"tid\": {}, \"ts\": {:.3f}, \"dur\": {:.3f}{}}}", sample.Scope < quotedNames.size() ? quotedNames[sample.Scope] : "\"?\"", category,
							lane.Thread, ToMicroseconds(sample.Begin, base), static_cast<double>(sample.GetDuration()) / 1000.0, args));
				}
			}
			if (frame.GpuState == ProfileGpuState::Complete)
			{
				const ProfileLane gpu = LayOutGpuSamples(frame);
				for (const ProfileSample& pass : gpu.Samples)
				{
					const ProfileScopeInfo* info = capture.FindScope(pass.Scope);
					AppendChromeEvent(out, first,
						fmt::format("{{\"name\": {}, \"cat\": \"GPU {}\", \"ph\": \"X\", \"pid\": 1, \"tid\": {}, \"ts\": {:.3f}, \"dur\": {:.3f}}}", pass.Scope < quotedNames.size() ? quotedNames[pass.Scope] : "\"?\"",
							info ? ProfileCategoryName(info->Category) : std::string_view("Other"), ChromeGpuThread, ToMicroseconds(frame.Begin + pass.Begin, base), static_cast<double>(pass.GetDuration()) / 1000.0));
				}
			}
			for (size_t counter = 0; counter < frame.Counters.size() && counter < capture.CounterInfos.size(); counter++)
			{
				if (!IsProfileCounterSet(frame.Counters[counter]))
					continue;
				std::string value;
				AppendNumber(value, frame.Counters[counter]);
				AppendChromeEvent(out, first, fmt::format("{{\"name\": {}, \"ph\": \"C\", \"pid\": 1, \"ts\": {:.3f}, \"args\": {{\"value\": {}}}}}", Quote(capture.CounterInfos[counter].Name), ToMicroseconds(frame.End, base), value));
			}
		}
		out += "\n]}\n";
		return out;
	}

	Result<void> ProfileCaptureFile::SaveChromeTrace(const ProfileCapture& capture, const std::filesystem::path& path)
	{
		if (path.has_parent_path())
		{
			if (Result<void> created = FileSystem::CreateDirectories(path.parent_path()); !created)
				return Error("cannot create the folder '{}': {}", FileSystem::ToUTF8(path.parent_path()), created.GetError());
		}
		if (Result<void> written = FileSystem::WriteTextAtomic(path, ToChromeTrace(capture)); !written)
			return Error("cannot write '{}': {}", FileSystem::ToUTF8(path), written.GetError());
		return {};
	}

}
