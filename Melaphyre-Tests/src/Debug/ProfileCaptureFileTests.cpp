#include <doctest/doctest.h>

#include "Debug/ProfileCaptureBuilder.h"
#include "TestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Debug/ProfileCaptureFile.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace Melaphyre;
using Melaphyre::Tests::ProfileCaptureBuilder;

namespace {

	constexpr int64_t Ms = 1'000'000;

	// A capture with every kind of content: two threads, a script sample with a context, a worker sample
	// that continues from an earlier frame, GPU passes, counters (one unset) and awkward names.
	ProfileCapture MakeCapture()
	{
		ProfileCaptureBuilder builder;
		builder.Capture.Gpu = ProfileGpuInfo{ true, "Test GPU", "" };
		const ProfileScopeId physics = builder.Scope("Physics Step", ProfileCategory::Physics);
		const ProfileScopeId script = builder.Scope("Player.OnUpdate", ProfileCategory::Scripts, ProfileScopeKind::Script, "Assets/Scripts/Player.lua");
		const ProfileScopeId quoted = builder.Scope("Name \"quoted\" \\ é", ProfileCategory::UI, ProfileScopeKind::UserMarker);
		const ProfileScopeId import = builder.Scope("Import Texture", ProfileCategory::Assets);
		const ProfileScopeId view = builder.Scope("Game View", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		const ProfileScopeId opaque = builder.Scope("Opaque", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		builder.Capture.CounterInfos = { { "Draw Calls", ProfileCounterUnit::Count, ProfileCategory::Rendering }, { "Lua Memory", ProfileCounterUnit::Bytes, ProfileCategory::Scripts } };
		builder.Capture.ContextNames[1234567890123456789ull] = "Hero";
		for (int index = 0; index < 3; index++)
		{
			ProfileFrame& frame = builder.Frame(16 * Ms);
			frame.Flags = index == 1 ? ProfileFrameFlags::Game | ProfileFrameFlags::Nested : ProfileFrameFlags::Game;
			builder.Sample(frame, physics, 1, 4, 1).Sample(frame, script, 4, 9, 1, 1234567890123456789ull).Sample(frame, quoted, 5, 6, 2);
			ProfileLane& worker = frame.Lanes.emplace_back();
			worker.Thread = 1;
			worker.Samples.push_back(ProfileSample{ frame.Begin - 2 * Ms, frame.End, 0, import, 0, ProfileSampleFlags::Continued | ProfileSampleFlags::Open });
			builder.Gpu(frame, view, 0, 9 * Ms).Gpu(frame, opaque, 1, 7 * Ms);
			frame.Counters = { 10.0 + index, index == 2 ? ProfileCounterNotSet : 4096.5 };
		}
		builder.Capture.Frames[2].DroppedScopes = 3;
		builder.Capture.Frames[2].Flags |= ProfileFrameFlags::Truncated;
		return builder.Capture;
	}

	bool SameCounters(const std::vector<double>& a, const std::vector<double>& b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t index = 0; index < a.size(); index++)
		{
			const bool bothUnset = !IsProfileCounterSet(a[index]) && !IsProfileCounterSet(b[index]);
			if (!bothUnset && a[index] != b[index])
				return false;
		}
		return true;
	}

	void CheckSameCapture(const ProfileCapture& loaded, const ProfileCapture& original)
	{
		CHECK(loaded.Application == original.Application);
		CHECK(loaded.BuildIdentity == original.BuildIdentity);
		CHECK(loaded.Gpu == original.Gpu);
		CHECK(loaded.Scopes == original.Scopes);
		CHECK(loaded.Threads == original.Threads);
		CHECK(loaded.CounterInfos == original.CounterInfos);
		CHECK(loaded.ContextNames == original.ContextNames);
		REQUIRE(loaded.Frames.size() == original.Frames.size());
		for (size_t index = 0; index < original.Frames.size(); index++)
		{
			const ProfileFrame& a = loaded.Frames[index];
			const ProfileFrame& b = original.Frames[index];
			CHECK(a.Index == b.Index);
			CHECK(a.Begin == b.Begin);
			CHECK(a.End == b.End);
			CHECK(a.Flags == b.Flags);
			CHECK(a.DroppedScopes == b.DroppedScopes);
			CHECK(a.Lanes == b.Lanes);
			CHECK(a.GpuState == b.GpuState);
			CHECK(a.Gpu == b.Gpu);
			CHECK(SameCounters(a.Counters, b.Counters));
		}
	}

	std::string ReplaceFirst(std::string text, std::string_view from, std::string_view to)
	{
		const size_t position = text.find(from);
		REQUIRE(position != std::string::npos);
		text.replace(position, from.size(), to);
		return text;
	}

}

TEST_SUITE("Profiler")
{
	TEST_CASE("ProfileCaptureFile: a capture survives saving and loading, plain and compressed")
	{
		const ProfileCapture original = MakeCapture();
		Result<ProfileCapture> fromJson = ProfileCaptureFile::FromJson(ProfileCaptureFile::ToJson(original));
		REQUIRE_MESSAGE(fromJson, (fromJson ? "" : fromJson.GetError()));
		CheckSameCapture(*fromJson, original);

		Result<std::vector<uint8_t>> compressed = ProfileCaptureFile::Encode(original, ProfileCaptureFile::Compression::Always);
		REQUIRE(compressed);
		CHECK((*compressed)[0] == 0x28);
		Result<ProfileCapture> decoded = ProfileCaptureFile::Decode(*compressed);
		REQUIRE(decoded);
		CheckSameCapture(*decoded, original);

		Tests::TemporaryDirectory directory("ProfilerCapture");
		const std::filesystem::path path = directory.GetPath() / "Captures" / "Run.mprof";
		REQUIRE(ProfileCaptureFile::Save(original, path));
		Result<ProfileCapture> loaded = ProfileCaptureFile::Load(path);
		REQUIRE(loaded);
		CheckSameCapture(*loaded, original);

		// An empty capture too.
		Result<ProfileCapture> empty = ProfileCaptureFile::FromJson(ProfileCaptureFile::ToJson(ProfileCaptureBuilder().Capture));
		REQUIRE(empty);
		CHECK(empty->Frames.empty());
	}

	TEST_CASE("ProfileCaptureFile: the Chrome trace export has thread names, complete events and counters")
	{
		const ProfileCapture capture = MakeCapture();
		const nlohmann::json trace = nlohmann::json::parse(ProfileCaptureFile::ToChromeTrace(capture));
		REQUIRE(trace.contains("traceEvents"));
		const nlohmann::json& events = trace["traceEvents"];
		REQUIRE(events.is_array());
		std::set<std::string> threadNames;
		size_t complete = 0;
		size_t gpu = 0;
		size_t counters = 0;
		bool scriptArgs = false;
		double firstFrameStart = -1.0;
		for (const nlohmann::json& event : events)
		{
			const std::string phase = event["ph"].get<std::string>();
			if (phase == "M" && event["name"] == "thread_name")
				threadNames.insert(event["args"]["name"].get<std::string>());
			if (phase == "X")
			{
				complete++;
				CHECK(event["dur"].get<double>() >= 0.0);
				CHECK(event.contains("ts"));
				CHECK(event.contains("tid"));
				if (event["tid"] == 1'000'000)
					gpu++;
				if (event["name"] == "Player.OnUpdate")
					scriptArgs = event["args"]["entity"] == "Hero" && event["args"]["script"] == "Assets/Scripts/Player.lua";
				if (event["name"] == "Frame" && firstFrameStart < 0.0)
					firstFrameStart = event["ts"].get<double>();
			}
			if (phase == "C")
			{
				counters++;
				CHECK(event["args"].contains("value"));
			}
		}
		CHECK(threadNames.contains("Main Thread"));
		CHECK(threadNames.contains("Worker"));
		// Per frame: 4 main-thread samples, 1 worker sample and 2 GPU passes.
		CHECK(complete == 3 * 7);
		CHECK(gpu == 3 * 2);
		// 3 draw-call values and 2 Lua memory values (unset in the last frame).
		CHECK(counters == 5);
		CHECK(scriptArgs);
		CHECK(firstFrameStart == 0.0);
	}

	TEST_CASE("ProfileCaptureFile: malformed captures are refused with a message")
	{
		const std::string valid = ProfileCaptureFile::ToJson(MakeCapture());
		REQUIRE(ProfileCaptureFile::FromJson(valid));
		// The first GPU pass's duration (9 ms) made far longer than a pass can be.
		const size_t gpu = valid.find("\"Gpu\": [");
		REQUIRE(gpu != std::string::npos);
		std::string longPass = valid;
		const size_t duration = longPass.find(",9000000", gpu);
		REQUIRE(duration != std::string::npos);
		longPass.replace(duration, 8, ",99000000000000");

		struct Case
		{
			const char* Name;
			std::string Text;
			const char* Fragment;
		};
		const std::vector<Case> cases = {
			{ "not JSON", "{ nope", "not valid JSON" },
			{ "not an object", "[1, 2]", "not a JSON object" },
			{ "another format", ReplaceFirst(valid, "Melaphyre Profile Capture", "Something Else"), "not a profiler capture" },
			{ "a newer version", ReplaceFirst(valid, "\"FileVersion\": 1", "\"FileVersion\": 99"), "newer engine" },
			{ "cut short", valid.substr(0, valid.rfind("\"FrameCount\"")) + "\"Extra\": 0}", "FrameCount" },
			{ "a wrong frame count", ReplaceFirst(valid, "\"FrameCount\": 3", "\"FrameCount\": 4"), "damaged" },
			{ "an unknown category", ReplaceFirst(valid, "\"Physics\", \"Code\"", "\"Physix\", \"Code\""), "unknown category" },
			{ "a scope out of range", ReplaceFirst(valid, "\"Samples\": [0,", "\"Samples\": [999,"), "scope 999" },
			{ "a sample ending before it begins", ReplaceFirst(valid, "\"Samples\": [0,0,16000000", "\"Samples\": [0,0,-5"), "ends before it begins" },
			{ "a time out of range", ReplaceFirst(valid, "\"Samples\": [0,0,16000000", "\"Samples\": [0,0,4611686018427387904"), "out of range" },
			{ "a GPU pass too long", longPass, "within range" },
			{ "a child outside its parent", ReplaceFirst(valid, "1,1000000,4000000,1,0,0", "1,1000000,17000000,1,0,0"), "is not inside" },
			{ "siblings that overlap", ReplaceFirst(valid, "1,1000000,4000000,1,0,0", "1,1000000,5000000,1,0,0"), "begins before" },
			{ "a depth that skips a level", ReplaceFirst(valid, "\"Samples\": [0,0,16000000,0,", "\"Samples\": [0,0,16000000,3,"), "does not nest" },
			{ "a context out of range", ReplaceFirst(valid, "9000000,1,0,1", "9000000,1,0,7"), "context 7" },
			{ "too deep", std::string(64, '[') + std::string(64, ']'), "nests deeper" },
			{ "a counter that is not a number", ReplaceFirst(valid, "\"Counters\": [10,", "\"Counters\": [\"ten\","), "not a number or null" },
		};
		for (const Case& test : cases)
		{
			CAPTURE(test.Name);
			Result<ProfileCapture> result = ProfileCaptureFile::FromJson(test.Text);
			REQUIRE_FALSE(result);
			CHECK_MESSAGE(result.GetError().find(test.Fragment) != std::string::npos, result.GetError());
		}

		// More JSON values than a capture can have: refused while parsing (with a small limit here; the real
		// one is MaxJsonValues).
		Result<ProfileCapture> tooMany = ProfileCaptureFile::FromJson(valid, 50);
		REQUIRE_FALSE(tooMany);
		CHECK(tooMany.GetError().find("more than 50 values") != std::string::npos);
		// Empty arrays cost a container each: 300 of them are over a budget of 1,000 values (each counts as
		// four), refused while parsing rather than built.
		std::string empties = "{\"Format\": \"Melaphyre Profile Capture\", \"Frames\": [";
		for (int index = 0; index < 300; index++)
			empties += index == 0 ? "[]" : ",[]";
		empties += "]}";
		Result<ProfileCapture> containers = ProfileCaptureFile::FromJson(empties, 1000);
		REQUIRE_FALSE(containers);
		CHECK(containers.GetError().find("more than 1000 values") != std::string::npos);

		// The writer refuses what the reader would.
		ProfileCapture broken = MakeCapture();
		broken.Frames[0].Lanes[0].Samples[1].End = broken.Frames[0].Lanes[0].Samples[1].Begin - 1;
		Result<std::vector<uint8_t>> refused = ProfileCaptureFile::Encode(broken);
		REQUIRE_FALSE(refused);
		CHECK(refused.GetError().find("ends before it begins") != std::string::npos);
		CHECK_FALSE(ProfileCaptureFile::Validate(broken));
		CHECK(ProfileCaptureFile::Validate(MakeCapture()));

		// Damaged compressed data.
		Result<std::vector<uint8_t>> compressed = ProfileCaptureFile::Encode(MakeCapture(), ProfileCaptureFile::Compression::Always);
		REQUIRE(compressed);
		compressed->resize(compressed->size() / 2);
		CHECK_FALSE(ProfileCaptureFile::Decode(*compressed));
		// A missing file.
		Result<ProfileCapture> missing = ProfileCaptureFile::Load("this/file/does/not/exist.mprof");
		REQUIRE_FALSE(missing);
		CHECK(missing.GetError().find("exist.mprof") != std::string::npos);
	}
}
