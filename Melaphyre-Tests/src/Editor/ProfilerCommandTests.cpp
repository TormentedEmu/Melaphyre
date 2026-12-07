#include <doctest/doctest.h>

#include "Debug/ProfilerTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Renderer/GpuTestEnvironment.h"

#include "Editor/ProfilerSession.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Renderer/GpuProfiler.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>

// profiler.*: recording, stepped and live captures, summaries, scripts, single frames, selection, files, and
// every argument checked (Docs/Design/Profiler.md §9). The unit-test editor has no GPU, so captures have no GPU
// timings and the verdict says why.

using namespace Melaphyre;

namespace {

	constexpr std::string_view SpinnerScript = R"lua(local Spinner = {}
function Spinner:OnUpdate(dt)
	self.transform:Rotate(Vec3(0, 90 * dt, 0))
end
return Spinner
)lua";

	// A project with two spinning cubes, in Play mode.
	void SetUpPlay(Tests::EditorFixture& fixture)
	{
		fixture.WriteAsset("Assets/Scripts/Spinner.lua", SpinnerScript);
		for (const char* name : { "Left", "Right" })
		{
			fixture.CreateEntity(Json{ { "name", name }, { "preset", "Cube" } });
			fixture.Call("lua.attach", Json{ { "entities", Json::array({ name }) }, { "script", "Assets/Scripts/Spinner.lua" } });
		}
		fixture.Call("play.start", Json{ { "paused", true } });
	}

	std::set<std::string> Names(const Json& entries, std::string_view key)
	{
		std::set<std::string> names;
		for (const Json& entry : entries)
			names.insert(entry[key].get<std::string>());
		return names;
	}

}

TEST_SUITE("Profiler")
{
	TEST_CASE("Profiler commands: start, stop, options and clear")
	{
		ProfilerResetScope profiler;
		Tests::EditorFixture fixture(false);
		Json state = fixture.Call("profiler.getState");
		CHECK(state["recording"] == false);
		CHECK(state["capture"]["state"] == "none");
		CHECK(state["gpu"]["supported"].is_boolean());
		// Without GPU timings the state says why (the unit-test editor has no device).
		if (!state["gpu"]["supported"].get<bool>())
			CHECK_FALSE(state["gpu"]["reason"].get<std::string>().empty());

		state = fixture.Call("profiler.start", Json{ { "editor", true }, { "history", 50 } });
		CHECK(state["recording"] == true);
		CHECK(state["editorDetail"] == true);
		CHECK(state["historySize"] == 50);
		CHECK(Profiler::IsEnabled());
		{
			ProfileFrameScope frame;
		}
		CHECK(fixture.Call("profiler.getState")["historyFrames"] == 1);

		state = fixture.Call("profiler.setOptions", Json{ { "editor", false } });
		CHECK(state["editorDetail"] == false);
		CHECK(state["recording"] == true);
		state = fixture.Call("profiler.stop");
		CHECK(state["recording"] == false);
		CHECK(state["historyFrames"] == 1);
		state = fixture.Call("profiler.clear");
		CHECK(state["historyFrames"] == 0);
	}

	TEST_CASE("Profiler commands: bad arguments are refused with errors that say why")
	{
		ProfilerResetScope profiler;
		Tests::EditorFixture fixture;
		fixture.Fail("profiler.start", Json{ { "history", 1 } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.start", Json{ { "editor", "yes" } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.setOptions", Json::object(), ErrorCode::InvalidParams);
		fixture.Fail("profiler.capture", Json{ { "frames", 0 } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.capture", Json{ { "frames", 10 }, { "live", 3 } }, ErrorCode::InvalidParams);
		const CommandError notPlaying = fixture.Fail("profiler.capture", Json{ { "frames", 10 } }, ErrorCode::WrongPlayMode);
		CHECK(notPlaying.Data["hint"].get<std::string>().find("live") != std::string::npos);
		fixture.Fail("profiler.getSummary", Json{ { "source", "bogus" } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.getSummary", Json{ { "thread", "render" } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.getSummary", Json{ { "top", 0 } }, ErrorCode::InvalidParams);
		// Nothing recorded yet.
		const CommandError empty = fixture.Fail("profiler.getSummary", Json::object(), ErrorCode::NotFound);
		CHECK(empty.Data["hint"].get<std::string>().find("profiler.start") != std::string::npos);
		fixture.Fail("profiler.getScripts", Json::object(), ErrorCode::NotFound);
		fixture.Fail("profiler.getFrame", Json::object(), ErrorCode::NotFound);
		fixture.Fail("profiler.getFrame", Json{ { "maxDepth", 0 } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.save", Json{ { "path", "" } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.save", Json{ { "path", "Captures/None.mprof" } }, ErrorCode::NotFound);
		fixture.Fail("profiler.save", Json{ { "path", "x.mprof" }, { "format", "pdf" } }, ErrorCode::InvalidParams);
		fixture.Fail("profiler.load", Json{ { "path", "Captures/Missing.mprof" } }, ErrorCode::InvalidFile);
		fixture.Fail("profiler.load", Json{ { "path", "../Outside.mprof" } }, ErrorCode::PathOutsideProject);
		fixture.Fail("profiler.select", Json::object(), ErrorCode::InvalidParams);
		fixture.Fail("profiler.select", Json{ { "frame", 12345 } }, ErrorCode::NotFound);
		// A refused command changes nothing: neither the source and tab a failing select names, nor the
		// selection and capture file a refused capture would reset.
		ProfilerSession& session = fixture.GetEditor().GetProfilerSession();
		session.SelectFrame(7);
		session.SetCaptureFile("Captures/Kept.mprof");
		fixture.Fail("profiler.select", Json{ { "source", "capture" }, { "tab", "gpu" }, { "frame", 12345 } }, ErrorCode::NotFound);
		CHECK(session.GetSource() == ProfilerSource::History);
		CHECK(session.GetTab() == ProfilerTab::Hierarchy);
		CHECK(session.GetSelectedFrame() == std::optional<uint64_t>(7));
		fixture.Fail("profiler.capture", Json{ { "frames", 10 } }, ErrorCode::WrongPlayMode);
		CHECK(session.GetSelectedFrame() == std::optional<uint64_t>(7));
		CHECK(session.GetCaptureFile() == std::filesystem::path("Captures/Kept.mprof"));
		session.SelectFrame(std::nullopt);
		session.SetCaptureFile({});

		// A file that is not a capture.
		fixture.WriteAsset("Assets/NotACapture.json", R"({"Format": "Something Else"})");
		const CommandError invalid = fixture.Fail("profiler.load", Json{ { "path", "Assets/NotACapture.json" } }, ErrorCode::InvalidFile);
		CHECK(invalid.Message.find("not a profiler capture") != std::string::npos);

		fixture.Call("play.start", Json{ { "paused", true } });
		const CommandError tooMany = fixture.Fail("profiler.capture", Json{ { "frames", 20000 } }, ErrorCode::InvalidValue);
		CHECK(tooMany.Message.find("10000") != std::string::npos);
		fixture.Call("play.stop");
	}

	TEST_CASE("Profiler commands: a stepped capture of Play frames is summarized, with its scripts and frames")
	{
		ProfilerResetScope profiler;
		Tests::EditorFixture fixture;
		SetUpPlay(fixture);

		const Json captured = fixture.Call("profiler.capture", Json{ { "frames", 12 } });
		CHECK(captured["capture"]["state"] == "complete");
		CHECK(captured["capture"]["frames"] == 12);
		CHECK(captured["stepped"]["frames"] == 12);
		// The unit-test editor has no GPU: nothing is rendered, and the verdict says so.
		CHECK(captured["stepped"]["rendered"] == false);
		CHECK(captured["summary"]["bound"] == "unknown");
		CHECK(captured["summary"]["gpuMs"].is_null());
		CHECK(captured["recording"] == false);
		CHECK(fixture.Call("play.state")["frame"] == 12);

		const Json summary = fixture.Call("profiler.getSummary", Json{ { "top", 1000 } });
		CHECK(summary["source"] == "capture");
		CHECK(summary["frames"] == 12);
		CHECK(summary["cpuMs"]["avg"].get<double>() >= 0.0);
		CHECK(summary["cpuMs"]["max"].get<double>() >= summary["cpuMs"]["p50"].get<double>());
		CHECK(summary["verdict"]["bound"] == "unknown");
		CHECK(summary["gpuMs"].is_null());
		const std::set<std::string> scopes = Names(summary["slowestByTotal"], "name");
		CHECK(scopes.contains("Scripting.Update"));
		CHECK(scopes.contains("Spinner.OnUpdate"));
		for (const Json& scope : summary["slowestBySelf"])
			CHECK(scope["selfMs"]["avg"].get<double>() >= 0.0);

		const Json scripts = fixture.Call("profiler.getScripts");
		REQUIRE(scripts["scripts"].size() == 1);
		CHECK(scripts["scripts"][0]["script"] == "Assets/Scripts/Spinner.lua");
		CHECK(scripts["scripts"][0]["entities"] == 2);
		CHECK(scripts["scripts"][0]["calls"] == 24);
		CHECK(Names(scripts["instances"], "script") == std::set<std::string>{ "Assets/Scripts/Spinner.lua" });
		std::set<std::string> entities;
		for (const Json& instance : scripts["instances"])
			entities.insert(instance["entity"]["name"].get<std::string>());
		CHECK(entities == std::set<std::string>{ "Left", "Right" });

		const Json frame = fixture.Call("profiler.getFrame", Json{ { "maxDepth", 3 } });
		REQUIRE_FALSE(frame["threads"].empty());
		CHECK(frame["threads"][0]["roots"][0]["name"] == "Frame");
		CHECK(frame["gpuState"] == "None");
		CHECK(frame["gpuMs"].is_null());
		bool game = false;
		for (const Json& flag : frame["flags"])
			game = game || flag == "game";
		CHECK(game);
		const uint64_t index = frame["frame"].get<uint64_t>();
		CHECK(fixture.Call("profiler.getFrame", Json{ { "frame", index } })["frame"] == index);
		fixture.Fail("profiler.getFrame", Json{ { "frame", index + 1000 } }, ErrorCode::NotFound);

		// A shorter window of the capture.
		CHECK(fixture.Call("profiler.getSummary", Json{ { "frames", 4 } })["frames"] == 4);

		// Selecting a frame: what the panel shows.
		Json state = fixture.Call("profiler.select", Json{ { "frame", index } });
		CHECK(state["view"]["selectedFrame"] == index);
		CHECK(state["view"]["source"] == "capture");
		state = fixture.Call("profiler.select", Json{ { "frame", nullptr }, { "source", "history" } });
		CHECK(state["view"]["selectedFrame"].is_null());
		CHECK(state["view"]["source"] == "history");
		CHECK(state["view"]["tab"] == "hierarchy");
		state = fixture.Call("profiler.select", Json{ { "tab", "gpu" } });
		CHECK(state["view"]["tab"] == "gpu");
		CHECK(fixture.GetEditor().GetProfilerSession().GetTab() == ProfilerTab::Gpu);
		fixture.Fail("profiler.select", Json{ { "tab", "flame" } }, ErrorCode::InvalidParams);
		fixture.Call("play.stop");
	}

	TEST_CASE("Profiler commands: captures are saved, loaded again and exported for Chrome")
	{
		ProfilerResetScope profiler;
		Tests::EditorFixture fixture;
		SetUpPlay(fixture);
		fixture.Call("profiler.capture", Json{ { "frames", 5 } });
		fixture.Call("play.stop");

		const Json saved = fixture.Call("profiler.save", Json{ { "path", "Captures/Run.mprof" } });
		CHECK(saved["frames"] == 5);
		CHECK(saved["format"] == "capture");
		CHECK(saved["bytes"].get<uint64_t>() > 0);
		const std::filesystem::path file = fixture.GetProjectDirectory() / "Captures" / "Run.mprof";
		CHECK(FileSystem::Exists(file));
		CHECK(fixture.Call("profiler.getState")["capture"]["file"].get<std::string>().find("Run.mprof") != std::string::npos);

		fixture.Call("profiler.clear");
		CHECK(fixture.Call("profiler.getState")["capture"]["frames"] == 0);
		const Json loaded = fixture.Call("profiler.load", Json{ { "path", "Captures/Run.mprof" } });
		CHECK(loaded["capture"]["frames"] == 5);
		CHECK(loaded["capture"]["state"] == "complete");
		CHECK(loaded["view"]["source"] == "capture");
		CHECK(loaded["buildIdentity"].get<std::string>().empty() == false);
		CHECK(fixture.Call("profiler.getScripts")["scripts"][0]["script"] == "Assets/Scripts/Spinner.lua");

		const Json chrome = fixture.Call("profiler.save", Json{ { "path", "Captures/Run.json" }, { "format", "chrome" } });
		CHECK(chrome["format"] == "chrome");
		Result<std::string> text = FileSystem::ReadText(fixture.GetProjectDirectory() / "Captures" / "Run.json");
		REQUIRE(text);
		const nlohmann::json trace = nlohmann::json::parse(*text);
		REQUIRE(trace["traceEvents"].is_array());
		CHECK(trace["traceEvents"].size() > 5);

		// The history can be saved too.
		fixture.Call("profiler.start");
		{
			ProfileFrameScope frame;
		}
		CHECK(fixture.Call("profiler.save", Json{ { "path", "Captures/History.mprof" }, { "source", "history" } })["frames"] == 1);
		// An absolute path outside the project works as well.
		const std::filesystem::path outside = fixture.GetTemporaryDirectory().GetPath() / "Elsewhere" / "Run.mprof";
		CHECK(fixture.Call("profiler.save", Json{ { "path", FileSystem::ToUTF8(outside) }, { "source", "history" } })["frames"] == 1);
		CHECK(FileSystem::Exists(outside));
	}

	TEST_CASE("Profiler commands: a live capture records the frames that follow")
	{
		ProfilerResetScope profiler;
		Tests::EditorFixture fixture(false);
		Json state = fixture.Call("profiler.capture", Json{ { "frames", 3 }, { "live", true } });
		CHECK(state["capture"]["state"] == "capturing");
		CHECK(state["recording"] == true);
		for (int index = 0; index < 2; index++)
		{
			ProfileFrameScope frame;
		}
		state = fixture.Call("profiler.getState");
		CHECK(state["capture"]["framesRecorded"] == 2);
		{
			ProfileFrameScope frame;
		}
		state = fixture.Call("profiler.getState");
		CHECK(state["capture"]["state"] == "complete");
		CHECK(state["capture"]["frames"] == 3);
		// The capture switched the profiler on for its frames only.
		CHECK(state["recording"] == false);
		CHECK(fixture.Call("profiler.getSummary")["frames"] == 3);
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU editor profiler: a stepped capture times the Game view's passes, without first-use work in its frames")
	{
		Tests::GpuTestScope gpu;
		ProfilerResetScope profiler;
		Tests::EditorFixture fixture(true, "3DStarter");
		EditorViewportService viewports(fixture.GetEditor());
		fixture.GetEditor().SetViewportService(&viewports);
		struct ViewportGuard
		{
			EditorContext& Editor;
			~ViewportGuard() { Editor.SetViewportService(nullptr); }
		} guard{ fixture.GetEditor() };
		fixture.Call("play.start");
		const Json captured = fixture.Call("profiler.capture", Json{ { "frames", 4 } });
		CHECK(captured["stepped"]["rendered"] == true);
		const Ref<const ProfileCapture> capture = Profiler::GetCapture();
		REQUIRE(capture.get() != nullptr);
		REQUIRE(capture->Frames.size() == 4);
		const bool timestamps = GraphicsDevice::Get().GetGpuProfiler().IsSupported();
		for (const ProfileFrame& frame : capture->Frames)
		{
			CAPTURE(frame.Index);
			// Without timestamps the frames have no GPU part (and none in flight).
			CHECK(frame.GpuState == (timestamps ? ProfileGpuState::Complete : ProfileGpuState::None));
			CHECK(frame.Gpu.empty() != timestamps);
			// The Game view's renderer and its pipelines were made by the render before the capture.
			for (const ProfileLane& lane : frame.Lanes)
			{
				for (const ProfileSample& sample : lane.Samples)
				{
					const ProfileScopeInfo* info = capture->FindScope(sample.Scope);
					REQUIRE(info != nullptr);
					CHECK(info->Name != "SceneRenderer::SceneRenderer");
				}
			}
		}
		fixture.Call("play.stop");
	}
}
