#include <doctest/doctest.h>

#include "Debug/ProfilerTestUtils.h"

#include "Melaphyre/Debug/ProfileCaptureFile.h"
#include "Melaphyre/Debug/Profiler.h"

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace Melaphyre;

namespace {

	// A one-shot signal between two threads (no sleeps: the tests wait on conditions).
	class Signal
	{
	public:
		void Raise()
		{
			std::lock_guard lock(m_Mutex);
			m_Raised = true;
			m_Condition.notify_all();
		}

		void Wait()
		{
			std::unique_lock lock(m_Mutex);
			m_Condition.wait(lock, [this] { return m_Raised; });
		}
	private:
		std::mutex m_Mutex;
		std::condition_variable m_Condition;
		bool m_Raised = false;
	};

	std::vector<std::string> SampleNames(const ProfileLane& lane)
	{
		std::vector<std::string> names;
		for (const ProfileSample& sample : lane.Samples)
			names.push_back(Profiler::GetScopeInfo(sample.Scope).Name);
		return names;
	}

}

TEST_SUITE("Profiler")
{
	TEST_CASE("Profiler: a frame records nested scopes with their times and depths")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId outer = Profiler::RegisterScope("Test Outer", ProfileCategory::Physics);
		const ProfileScopeId inner = Profiler::RegisterScope("Test Inner", ProfileCategory::Scripts);
		Profiler::SetEnabled(true);

		Profiler::BeginFrame();
		fixture.Advance(1);
		{
			ProfileScope a(outer);
			fixture.Advance(2);
			{
				ProfileScope b(inner, 42);
				fixture.Advance(3);
			}
			fixture.Advance(1);
		}
		fixture.Advance(1);
		Profiler::EndFrame();

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 1);
		const ProfileFrame& frame = history.GetFrame(0);
		CHECK(frame.GetDuration() == 8 * ProfilerTestFixture::Millisecond);
		REQUIRE(frame.Lanes.size() == 1);
		const ProfileLane& lane = frame.Lanes[0];
		CHECK(SampleNames(lane) == std::vector<std::string>{ "Frame", "Test Outer", "Test Inner" });
		CHECK(lane.Samples[0].Depth == 0);
		CHECK(lane.Samples[1].Depth == 1);
		CHECK(lane.Samples[2].Depth == 2);
		CHECK(lane.Samples[1].GetDuration() == 6 * ProfilerTestFixture::Millisecond);
		CHECK(lane.Samples[2].GetDuration() == 3 * ProfilerTestFixture::Millisecond);
		CHECK(lane.Samples[2].Context == 42);
		CHECK(Profiler::GetScopeInfo(outer).Category == ProfileCategory::Physics);
		const std::optional<double> cpu = Profiler::GetLastCpuFrameTime();
		REQUIRE(cpu);
		CHECK(*cpu == doctest::Approx(8.0));
	}

	TEST_CASE("Profiler: nothing is recorded while it is off")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId scope = Profiler::RegisterScope("Test Off", ProfileCategory::Other);
		Profiler::BeginFrame();
		CHECK_FALSE(Profiler::BeginScope(scope));
		{
			ProfileScope ignored(scope);
		}
		Profiler::EndFrame();
		CHECK(Profiler::GetHistory().GetFrameCount() == 0);
		CHECK_FALSE(Profiler::GetLastCpuFrameTime().has_value());
	}

	TEST_CASE("Profiler: the same scope registration gives the same id")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId a = Profiler::RegisterScope("Test Same", ProfileCategory::Audio);
		const ProfileScopeId b = Profiler::RegisterScope("Test Same", ProfileCategory::Audio);
		const ProfileScopeId other = Profiler::RegisterScope("Test Same", ProfileCategory::Audio, ProfileScopeKind::Script, "Assets/Scripts/A.lua");
		CHECK(a == b);
		CHECK(a != other);
		CHECK(Profiler::GetScopeInfo(other).Source == "Assets/Scripts/A.lua");
		CHECK(Profiler::GetScopeInfo(FrameScopeId).Name == "Frame");
	}

	TEST_CASE("Profiler: threads record into lanes of their own")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId work = Profiler::RegisterScope("Test Worker Job", ProfileCategory::Assets);
		const ProfileScopeId mainWork = Profiler::RegisterScope("Test Main Work", ProfileCategory::Other);
		Profiler::SetEnabled(true);

		Profiler::BeginFrame();
		{
			ProfileScope scope(mainWork);
			std::thread worker([&] {
				Profiler::SetThreadName("Test Worker");
				ProfileScope job(work);
				ProfileScope nested(work);
			});
			worker.join();
		}
		Profiler::EndFrame();

		const ProfileFrame& frame = Profiler::GetHistory().GetFrame(0);
		REQUIRE(frame.Lanes.size() == 2);
		CHECK(SampleNames(frame.Lanes[0]) == std::vector<std::string>{ "Frame", "Test Main Work" });
		CHECK(SampleNames(frame.Lanes[1]) == std::vector<std::string>{ "Test Worker Job", "Test Worker Job" });
		CHECK(frame.Lanes[1].Samples[0].Depth == 0);
		CHECK(frame.Lanes[1].Samples[1].Depth == 1);
		CHECK(Profiler::GetHistory().GetThreadName(frame.Lanes[1].Thread) == "Test Worker");
		CHECK(Profiler::GetHistory().GetThreadName(frame.Lanes[0].Thread) != "Test Worker");
	}

	TEST_CASE("Profiler: a worker scope that spans frames is split between them")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId import = Profiler::RegisterScope("Test Long Import", ProfileCategory::Assets);
		Profiler::SetEnabled(true);
		Signal begun;
		Signal mayEnd;
		Signal ended;

		Profiler::BeginFrame();
		std::thread worker([&] {
			{
				ProfileScope scope(import);
				begun.Raise();
				mayEnd.Wait();
			}
			ended.Raise();
		});
		begun.Wait();
		fixture.Advance(5);
		Profiler::EndFrame();
		Profiler::BeginFrame();
		mayEnd.Raise();
		ended.Wait();
		fixture.Advance(5);
		Profiler::EndFrame();
		worker.join();

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 2);
		REQUIRE(history.GetFrame(0).Lanes.size() == 2);
		const ProfileSample& first = history.GetFrame(0).Lanes[1].Samples.at(0);
		CHECK(first.Scope == import);
		CHECK((first.Flags & ProfileSampleFlags::Open) != 0);
		CHECK(first.End == history.GetFrame(0).End);
		REQUIRE(history.GetFrame(1).Lanes.size() == 2);
		const ProfileSample& second = history.GetFrame(1).Lanes[1].Samples.at(0);
		CHECK(second.Scope == import);
		CHECK((second.Flags & ProfileSampleFlags::Continued) != 0);
		CHECK((second.Flags & ProfileSampleFlags::Open) == 0);
	}

	TEST_CASE("Profiler: the history ring keeps the most recent frames")
	{
		ProfilerTestFixture fixture;
		Profiler::SetHistorySize(3);
		Profiler::SetEnabled(true);
		for (int frame = 0; frame < 5; frame++)
		{
			ProfileFrameScope scope;
			fixture.Advance(frame + 1);
		}
		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 3);
		CHECK(history.GetFrame(0).GetDuration() == 3 * ProfilerTestFixture::Millisecond);
		CHECK(history.GetFrame(2).GetDuration() == 5 * ProfilerTestFixture::Millisecond);
		CHECK(history.GetFrame(1).Index == history.GetFrame(0).Index + 1);
		const std::optional<size_t> found = history.FindFrame(history.GetFrame(2).Index);
		REQUIRE(found);
		CHECK(*found == 2);

		// Growing keeps what is there; shrinking keeps the newest.
		Profiler::SetHistorySize(10);
		CHECK(Profiler::GetHistory().GetFrameCount() == 3);
		Profiler::SetHistorySize(2);
		REQUIRE(Profiler::GetHistory().GetFrameCount() == 2);
		CHECK(Profiler::GetHistory().GetFrame(1).GetDuration() == 5 * ProfilerTestFixture::Millisecond);
		Profiler::Clear();
		CHECK(Profiler::GetHistory().GetFrameCount() == 0);
	}

	TEST_CASE("Profiler: a capture records the next frames and switches the profiler off again")
	{
		ProfilerTestFixture fixture;
		CHECK_FALSE(Profiler::IsEnabled());
		Profiler::StartCapture(2);
		CHECK(Profiler::IsEnabled());
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Capturing);
		for (int frame = 0; frame < 3; frame++)
		{
			ProfileFrameScope scope;
			fixture.Advance(1);
		}
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Complete);
		CHECK(Profiler::GetCaptureStatus().FramesRecorded == 2);
		CHECK_FALSE(Profiler::IsEnabled());
		const Ref<const ProfileCapture> capture = Profiler::GetCapture();
		REQUIRE(capture.get() != nullptr);
		CHECK(capture->Frames.size() == 2);
		CHECK(capture->FindScope(FrameScopeId) != nullptr);
		CHECK_FALSE(capture->Threads.empty());
	}

	TEST_CASE("Profiler: a capture waits for its frames' GPU timings")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId pass = Profiler::RegisterScope("Test Pass", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		Profiler::StartCapture(1);
		Profiler::BeginFrame();
		const uint64_t index = Profiler::GetCurrentFrameIndex();
		CHECK(index != 0);
		Profiler::NoteGpuWork(index);
		Profiler::EndFrame();
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Finishing);
		CHECK(Profiler::GetHistory().GetFrame(0).GpuState == ProfileGpuState::Pending);

		const std::vector<ProfileGpuSample> samples = { { 4 * ProfilerTestFixture::Millisecond, pass, 0 }, { ProfilerTestFixture::Millisecond, pass, 1 } };
		Profiler::DeliverGpuResults(index, samples, ProfileGpuState::Complete);
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Complete);
		const Ref<const ProfileCapture> capture = Profiler::GetCapture();
		REQUIRE(capture.get() != nullptr);
		REQUIRE(capture->Frames.size() == 1);
		CHECK(capture->Frames[0].GpuState == ProfileGpuState::Complete);
		CHECK(capture->Frames[0].Gpu == samples);
		const std::optional<int64_t> gpu = capture->Frames[0].GetGpuTime();
		REQUIRE(gpu);
		CHECK(*gpu == 4 * ProfilerTestFixture::Millisecond);
		CHECK(Profiler::GetHistory().GetFrame(0).GpuState == ProfileGpuState::Complete);
		const std::optional<double> last = Profiler::GetLastGpuFrameTime();
		REQUIRE(last);
		CHECK(*last == doctest::Approx(4.0));
	}

	TEST_CASE("Profiler: a capture whose GPU timings never come is finished without them")
	{
		ProfilerTestFixture fixture;
		Profiler::StartCapture(1);
		Profiler::BeginFrame();
		Profiler::NoteGpuWork(Profiler::GetCurrentFrameIndex());
		Profiler::EndFrame();
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Finishing);
		Profiler::FinishCaptureWithoutGpu();
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Complete);
		REQUIRE(Profiler::GetCapture().get() != nullptr);
		CHECK(Profiler::GetCapture()->Frames[0].GpuState == ProfileGpuState::Unavailable);
	}

	TEST_CASE("Profiler: a frame begun inside another is recorded as a nested frame of its own")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId paused = Profiler::RegisterScope("Test Paused Script", ProfileCategory::Scripts);
		const ProfileScopeId editor = Profiler::RegisterScope("Test Pumped Editor", ProfileCategory::Other);
		Profiler::SetEnabled(true);

		Profiler::BeginFrame();
		{
			ProfileScope script(paused);
			fixture.Advance(1);
			for (int pumped = 0; pumped < 2; pumped++)
			{
				ProfileFrameScope nested;
				ProfileScope work(editor);
				fixture.Advance(10);
			}
			fixture.Advance(1);
		}
		Profiler::EndFrame();

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 3);
		for (size_t index = 0; index < 2; index++)
		{
			const ProfileFrame& nested = history.GetFrame(index);
			CHECK((nested.Flags & ProfileFrameFlags::Nested) != 0);
			REQUIRE(nested.Lanes.size() == 1);
			CHECK(SampleNames(nested.Lanes[0]) == std::vector<std::string>{ "Frame", "Test Pumped Editor" });
			CHECK(nested.GetDuration() == 10 * ProfilerTestFixture::Millisecond);
		}
		const ProfileFrame& outer = history.GetFrame(2);
		CHECK((outer.Flags & ProfileFrameFlags::Nested) == 0);
		CHECK(SampleNames(outer.Lanes[0]) == std::vector<std::string>{ "Frame", "Test Paused Script" });
		CHECK(outer.GetDuration() == 22 * ProfilerTestFixture::Millisecond);
		CHECK(outer.Index < history.GetFrame(0).Index);
	}

	TEST_CASE("Profiler: scopes beyond a full buffer or the depth limit are dropped and counted")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId scope = Profiler::RegisterScope("Test Deep", ProfileCategory::Other);
		Profiler::SetEnabled(true);

		Profiler::BeginFrame();
		std::vector<bool> recorded;
		for (uint32_t depth = 0; depth < Profiler::MaxDepth + 5; depth++)
			recorded.push_back(Profiler::BeginScope(scope));
		for (size_t index = recorded.size(); index > 0; index--)
		{
			if (recorded[index - 1])
				Profiler::EndScope(scope);
		}
		// More scopes than the main thread's buffer holds in one frame.
		for (uint32_t index = 0; index < Profiler::MainThreadBufferRecords / 2 + 10; index++)
		{
			ProfileScope many(scope);
		}
		Profiler::EndFrame();

		REQUIRE(Profiler::GetHistory().GetFrameCount() == 1);
		const ProfileFrame& frame = Profiler::GetHistory().GetFrame(0);
		CHECK((frame.Flags & ProfileFrameFlags::Truncated) != 0);
		CHECK(frame.DroppedScopes > 5);
		CHECK(Profiler::GetDroppedScopeCount() == frame.DroppedScopes);
		// Every recorded scope is closed: the tree is consistent.
		const bool closed = std::all_of(frame.Lanes[0].Samples.begin(), frame.Lanes[0].Samples.end(), [](const ProfileSample& sample) { return sample.End >= sample.Begin; });
		CHECK(closed);

		// The next frame records normally.
		{
			ProfileFrameScope next;
			ProfileScope one(scope);
		}
		CHECK(Profiler::GetHistory().GetFrame(1).DroppedScopes == 0);
		CHECK(Profiler::GetHistory().GetFrame(1).Lanes[0].Samples.size() == 2);
	}

	TEST_CASE("Profiler: user samples pair inside one callback")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId a = Profiler::RegisterScope("Test Marker A", ProfileCategory::Scripts, ProfileScopeKind::UserMarker);
		const ProfileScopeId b = Profiler::RegisterScope("Test Marker B", ProfileCategory::Scripts, ProfileScopeKind::UserMarker);
		Profiler::SetEnabled(true);
		Profiler::BeginFrame();

		CHECK(Profiler::EndUserSample() == ProfileUserSampleResult::NotOpen);
		CHECK(Profiler::BeginUserSample(a) == ProfileUserSampleResult::Ok);
		CHECK(Profiler::EndUserSample(b) == ProfileUserSampleResult::NameMismatch);
		CHECK(Profiler::EndUserSample(a) == ProfileUserSampleResult::Ok);
		CHECK(Profiler::GetUserSampleDepth() == 0);

		// A callback cannot end what was begun before it, and what it leaves open ends when it returns.
		CHECK(Profiler::BeginUserSample(a) == ProfileUserSampleResult::Ok);
		{
			ProfileUserSampleFrame callback;
			CHECK(Profiler::EndUserSample() == ProfileUserSampleResult::NotOpen);
			CHECK(Profiler::BeginUserSample(b) == ProfileUserSampleResult::Ok);
			CHECK(Profiler::BeginUserSample(b) == ProfileUserSampleResult::Ok);
			ProfileScopeId first = 0;
			CHECK(callback.Leave(&first) == 2);
			CHECK(first == b);
		}
		CHECK(Profiler::GetUserSampleDepth() == 1);
		CHECK(Profiler::GetInnermostUserSample() == a);

		// Too deep.
		for (uint32_t depth = 1; depth < Profiler::MaxUserSampleDepth; depth++)
			CHECK(Profiler::BeginUserSample(b) == ProfileUserSampleResult::Ok);
		CHECK(Profiler::BeginUserSample(b) == ProfileUserSampleResult::TooDeep);

		// The frame ends whatever is still open.
		Profiler::EndFrame();
		CHECK(Profiler::GetUserSampleDepth() == 0);
		const ProfileFrame& frame = Profiler::GetHistory().GetFrame(0);
		size_t markers = 0;
		for (const ProfileSample& sample : frame.Lanes[0].Samples)
		{
			if (sample.Scope == a || sample.Scope == b)
				markers++;
		}
		// a (ended), a (open to the end), two b in the callback, and the b that filled the stack.
		CHECK(markers == 4 + (Profiler::MaxUserSampleDepth - 1));
	}

	TEST_CASE("Profiler: user samples pair the same way while it is off")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId a = Profiler::RegisterScope("Test Marker Off", ProfileCategory::Scripts, ProfileScopeKind::UserMarker);
		CHECK(Profiler::BeginUserSample(a) == ProfileUserSampleResult::Ok);
		CHECK(Profiler::EndUserSample() == ProfileUserSampleResult::Ok);
		CHECK(Profiler::EndUserSample() == ProfileUserSampleResult::NotOpen);
	}

	TEST_CASE("Profiler: editor scopes nested in editor scopes collapse without editor detail")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId ui = Profiler::RegisterScope("Test Editor UI", ProfileCategory::Editor);
		const ProfileScopeId panel = Profiler::RegisterScope("Test Editor Panel", ProfileCategory::Editor);
		const ProfileScopeId game = Profiler::RegisterScope("Test Game View Render", ProfileCategory::Rendering);
		Profiler::SetEnabled(true);

		auto record = [&] {
			ProfileFrameScope frame;
			ProfileScope a(ui);
			ProfileScope b(panel);
			ProfileScope c(game);
		};
		record();
		Profiler::SetEditorDetail(true);
		record();

		CHECK(SampleNames(Profiler::GetHistory().GetFrame(0).Lanes[0]) == std::vector<std::string>{ "Frame", "Test Editor UI", "Test Game View Render" });
		CHECK(SampleNames(Profiler::GetHistory().GetFrame(1).Lanes[0]) == std::vector<std::string>{ "Frame", "Test Editor UI", "Test Editor Panel", "Test Game View Render" });
	}

	TEST_CASE("Profiler: counters are recorded per frame")
	{
		ProfilerTestFixture fixture;
		const ProfileCounterId draws = Profiler::RegisterCounter("Test Draw Calls", ProfileCounterUnit::Count, ProfileCategory::Rendering);
		const ProfileCounterId bytes = Profiler::RegisterCounter("Test Bytes", ProfileCounterUnit::Bytes, ProfileCategory::Scripts);
		CHECK(Profiler::RegisterCounter("Test Draw Calls", ProfileCounterUnit::Bytes, ProfileCategory::Other) == draws);
		double value = 10.0;
		Profiler::SetCounterCollector([&] { Profiler::SetCounter(draws, value); });
		Profiler::SetEnabled(true);
		{
			ProfileFrameScope frame;
		}
		value = 20.0;
		{
			ProfileFrameScope frame;
			Profiler::SetCounter(bytes, 1024.0);
		}
		Profiler::SetCounterCollector(nullptr);

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrame(0).Counters.size() > bytes);
		CHECK(history.GetFrame(0).Counters[draws] == 10.0);
		CHECK_FALSE(IsProfileCounterSet(history.GetFrame(0).Counters[bytes]));
		CHECK(history.GetFrame(1).Counters[draws] == 20.0);
		CHECK(history.GetFrame(1).Counters[bytes] == 1024.0);
		const std::vector<ProfileCounterInfo> counters = history.GetCounters();
		REQUIRE(counters.size() > bytes);
		CHECK(counters[bytes].Unit == ProfileCounterUnit::Bytes);
		CHECK(counters[draws].Category == ProfileCategory::Rendering);
	}

	TEST_CASE("Profiler: switching on in the middle of a frame starts with the next frame")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId scope = Profiler::RegisterScope("Test Mid Frame", ProfileCategory::Other);
		Profiler::BeginFrame();
		Profiler::SetEnabled(true);
		{
			ProfileScope stray(scope);
		}
		Profiler::EndFrame();
		CHECK(Profiler::GetHistory().GetFrameCount() == 0);
		{
			ProfileFrameScope frame;
			ProfileScope recorded(scope);
		}
		REQUIRE(Profiler::GetHistory().GetFrameCount() == 1);
		CHECK(SampleNames(Profiler::GetHistory().GetFrame(0).Lanes[0]) == std::vector<std::string>{ "Frame", "Test Mid Frame" });

		// Switching off in the middle of a frame still publishes what that frame recorded.
		Profiler::BeginFrame();
		{
			ProfileScope before(scope);
		}
		Profiler::SetEnabled(false);
		{
			ProfileScope after(scope);
		}
		Profiler::EndFrame();
		REQUIRE(Profiler::GetHistory().GetFrameCount() == 2);
		CHECK(SampleNames(Profiler::GetHistory().GetFrame(1).Lanes[0]) == std::vector<std::string>{ "Frame", "Test Mid Frame" });
	}

	TEST_CASE("Profiler: frames inside a scope begun outside every frame are recorded")
	{
		// The shape of Application::Run when the profiler is switched on before the loop: the loop's own
		// scope is outside every frame and stays open around all of them.
		ProfilerTestFixture fixture;
		const ProfileScopeId loop = Profiler::RegisterScope("Test Run Loop", ProfileCategory::Other);
		const ProfileScopeId work = Profiler::RegisterScope("Test Loop Work", ProfileCategory::Other);
		Profiler::SetEnabled(true);
		{
			ProfileScope run(loop);
			for (int index = 0; index < 2; index++)
			{
				ProfileFrameScope frame;
				ProfileScope inner(work);
				fixture.Advance(1);
			}
		}
		{
			ProfileFrameScope after;
		}
		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 3);
		CHECK(SampleNames(history.GetFrame(0).Lanes[0]) == std::vector<std::string>{ "Frame", "Test Loop Work" });
		CHECK(SampleNames(history.GetFrame(1).Lanes[0]) == std::vector<std::string>{ "Frame", "Test Loop Work" });
		CHECK(SampleNames(history.GetFrame(2).Lanes[0]) == std::vector<std::string>{ "Frame" });
	}

	TEST_CASE("Profiler: the frame scope's id outside BeginFrame records a stand-in scope, never a frame")
	{
		ProfilerTestFixture fixture;
		Profiler::SetEnabled(true);
		{
			ProfileScope outside(FrameScopeId);
		}
		{
			ProfileFrameScope frame;
			ProfileScope fallback(FrameScopeId);
			fixture.Advance(1);
		}
		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 1);
		CHECK(SampleNames(history.GetFrame(0).Lanes[0]) == std::vector<std::string>{ "Frame", "Unknown Scope" });
		CHECK(Profiler::GetScopeInfo(UnknownScopeId).Name == "Unknown Scope");
	}

	TEST_CASE("Profiler: a worker scope that ends between frames never ends before its part begins")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId import = Profiler::RegisterScope("Test Between Frames Import", ProfileCategory::Assets);
		Profiler::SetEnabled(true);
		Signal begun;
		Signal mayEnd;
		Signal ended;

		Profiler::BeginFrame();
		std::thread worker([&] {
			{
				ProfileScope scope(import);
				begun.Raise();
				mayEnd.Wait();
			}
			ended.Raise();
		});
		begun.Wait();
		fixture.Advance(5);
		Profiler::EndFrame();
		// The worker ends while the main thread is between frames (a minimized window's wait).
		fixture.Advance(2);
		mayEnd.Raise();
		ended.Wait();
		fixture.Advance(3);
		Profiler::BeginFrame();
		fixture.Advance(1);
		Profiler::EndFrame();
		worker.join();

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 2);
		REQUIRE(history.GetFrame(1).Lanes.size() == 2);
		const ProfileSample& continued = history.GetFrame(1).Lanes[1].Samples.at(0);
		CHECK((continued.Flags & ProfileSampleFlags::Continued) != 0);
		CHECK(continued.End >= continued.Begin);
		// What the engine writes, it reads back.
		CHECK(ProfileCaptureFile::FromJson(ProfileCaptureFile::ToJson(Profiler::SnapshotHistory())));
	}

	TEST_CASE("Profiler: a worker scope begun after the frame ended but before the drain never ends before it begins")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId import = Profiler::RegisterScope("Test Late Import", ProfileCategory::Assets);
		Profiler::SetEnabled(true);
		Signal begun;
		Signal mayEnd;
		Profiler::BeginFrame();
		fixture.Advance(4);
		// The worker's clock reading is later than the frame's end (it began between EndFrame's end record
		// and the drain of the worker threads).
		std::thread worker([&] {
			fixture.Advance(10);
			{
				ProfileScope scope(import);
				begun.Raise();
				mayEnd.Wait();
			}
		});
		begun.Wait();
		fixture.Advance(-10);
		Profiler::EndFrame();
		mayEnd.Raise();
		worker.join();
		{
			ProfileFrameScope next;
			fixture.Advance(1);
		}

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 2);
		for (size_t frame = 0; frame < history.GetFrameCount(); frame++)
		{
			for (const ProfileLane& lane : history.GetFrame(frame).Lanes)
			{
				for (const ProfileSample& sample : lane.Samples)
					CHECK(sample.End >= sample.Begin);
			}
		}
		// What the engine records, it writes and reads back.
		const ProfileCapture snapshot = Profiler::SnapshotHistory();
		CHECK(ProfileCaptureFile::Validate(snapshot));
		CHECK(ProfileCaptureFile::FromJson(ProfileCaptureFile::ToJson(snapshot)));
		CHECK(ProfileCaptureFile::Encode(snapshot));
	}

	TEST_CASE("Profiler: an outer frame continues a worker scope where the nested frame's part ended")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId import = Profiler::RegisterScope("Test Nested Import", ProfileCategory::Assets);
		Profiler::SetEnabled(true);
		Signal begun;
		Signal mayEnd;
		Profiler::BeginFrame();
		fixture.Advance(1);
		std::thread worker([&] {
			{
				ProfileScope scope(import);
				begun.Raise();
				mayEnd.Wait();
			}
		});
		begun.Wait();
		fixture.Advance(2);
		{
			// A frame inside the outer one (a stepped capture's frame) publishes the worker's first part.
			ProfileFrameScope nested;
			fixture.Advance(3);
		}
		fixture.Advance(4);
		mayEnd.Raise();
		worker.join();
		Profiler::EndFrame();

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 2);
		const ProfileFrame& inner = history.GetFrame(0);
		const ProfileFrame& outer = history.GetFrame(1);
		REQUIRE((inner.Flags & ProfileFrameFlags::Nested) != 0);
		REQUIRE(inner.Lanes.size() == 2);
		REQUIRE(outer.Lanes.size() == 2);
		const ProfileSample& first = inner.Lanes[1].Samples.at(0);
		const ProfileSample& rest = outer.Lanes[1].Samples.at(0);
		CHECK((rest.Flags & ProfileSampleFlags::Continued) != 0);
		// The parts follow each other: the outer frame's part starts where the nested frame's ended.
		CHECK(rest.Begin == first.End);
		CHECK(rest.Begin > outer.Begin);
	}

	TEST_CASE("Profiler: a name a thread gave itself before recording dies with the thread")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId scope = Profiler::RegisterScope("Test Unnamed Work", ProfileCategory::Other);
		// Named while the profiler is off, exits without recording.
		std::thread named([] { Profiler::SetThreadName("Test Named Then Gone"); });
		named.join();
		Profiler::SetEnabled(true);
		Profiler::BeginFrame();
		std::thread unnamed([scope] { ProfileScope work(scope); });
		unnamed.join();
		Profiler::EndFrame();
		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 1);
		REQUIRE(history.GetFrame(0).Lanes.size() == 2);
		CHECK(history.GetThreadName(history.GetFrame(0).Lanes[1].Thread) != "Test Named Then Gone");
		// A thread that names itself and then records gets its name.
		Profiler::BeginFrame();
		std::thread worker([scope] {
			Profiler::SetThreadName("Test Named Worker");
			ProfileScope work(scope);
		});
		worker.join();
		Profiler::EndFrame();
		REQUIRE(history.GetFrame(1).Lanes.size() == 2);
		CHECK(history.GetThreadName(history.GetFrame(1).Lanes[1].Thread) == "Test Named Worker");
	}

	TEST_CASE("Profiler: frames leaving the history hand their lanes' sample storage to new frames")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId scope = Profiler::RegisterScope("Test Many Scopes", ProfileCategory::Other);
		Profiler::SetHistorySize(2);
		Profiler::SetEnabled(true);
		{
			ProfileFrameScope big;
			for (int index = 0; index < 100; index++)
				ProfileScope many(scope);
		}
		for (int frame = 0; frame < 3; frame++)
		{
			ProfileFrameScope small;
			ProfileScope one(scope);
		}
		// The big frame left the history two frames ago; its lane's vector holds the newest frame's samples.
		const ProfileFrame& newest = Profiler::GetHistory().GetFrame(1);
		REQUIRE(newest.Lanes.size() == 1);
		CHECK(newest.Lanes[0].Samples.size() == 2);
		CHECK(newest.Lanes[0].Samples.capacity() >= 101);
	}

	TEST_CASE("Profiler: without timestamps or a device, the GPU info says why")
	{
		ProfilerTestFixture fixture;
		const ProfileGpuInfo gpu = Profiler::GetGpuInfo();
		CHECK((gpu.Supported || !gpu.Reason.empty()));
	}

	TEST_CASE("Profiler: switching off during a capture ends it with the frames it has")
	{
		ProfilerTestFixture fixture;
		Profiler::StartCapture(10);
		for (int frame = 0; frame < 2; frame++)
		{
			ProfileFrameScope scope;
			fixture.Advance(1);
		}
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Capturing);
		Profiler::SetEnabled(false);
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Complete);
		const Ref<const ProfileCapture> capture = Profiler::GetCapture();
		REQUIRE(capture.get() != nullptr);
		CHECK(capture->Frames.size() == 2);
		// Switching on again does not restart it.
		Profiler::SetEnabled(true);
		{
			ProfileFrameScope scope;
		}
		CHECK(Profiler::GetCaptureStatus().State == ProfileCaptureState::Complete);
		CHECK(Profiler::GetCapture()->Frames.size() == 2);
	}

	TEST_CASE("Profiler: script contexts are named when the frame is published")
	{
		ProfilerTestFixture fixture;
		const ProfileScopeId script = Profiler::RegisterScope("Player.OnUpdate", ProfileCategory::Scripts, ProfileScopeKind::Script, "Assets/Scripts/Player.lua");
		int calls = 0;
		Profiler::SetContextNamer([&](uint64_t context) {
			calls++;
			return context == 7 ? std::string("Hero") : std::string();
		});
		Profiler::SetEnabled(true);
		for (int frame = 0; frame < 2; frame++)
		{
			ProfileFrameScope scope;
			ProfileScope update(script, 7);
		}
		CHECK(calls == 1);
		CHECK(Profiler::GetHistory().GetContextName(7) == "Hero");
		const ProfileCapture snapshot = Profiler::SnapshotHistory();
		CHECK(snapshot.Frames.size() == 2);
		CHECK(snapshot.GetContextName(7) == "Hero");
		REQUIRE(snapshot.FindScope(script));
		CHECK(snapshot.FindScope(script)->Source == "Assets/Scripts/Player.lua");
	}

	TEST_CASE("Profiler: names of entities that no kept frame refers to are dropped")
	{
		ProfilerTestFixture fixture;
		Profiler::SetContextNamer([](uint64_t context) { return "Entity " + std::to_string(context); });
		const ProfileScopeId call = Profiler::RegisterScope("Test.OnUpdate", ProfileCategory::Scripts, ProfileScopeKind::Script, "Assets/Scripts/Test.lua");
		Profiler::SetHistorySize(2);
		Profiler::SetEnabled(true);
		// A game that spawns a scripted entity every frame.
		for (uint64_t context = 1; context <= 10000; context++)
		{
			ProfileFrameScope frame;
			ProfileScope scope(call, context);
		}
		CHECK(Profiler::GetContextName(10000) == "Entity 10000");
		CHECK(Profiler::GetContextName(9999) == "Entity 9999");
		CHECK(Profiler::GetContextName(1).empty());
	}

	TEST_CASE("Profiler: function signatures become short scope names")
	{
		CHECK(ProfileFunctionName("bool __cdecl Melaphyre::SceneRenderer::Render(class Melaphyre::Scene &,const struct Melaphyre::SceneRendererOptions &)", "Render") == "SceneRenderer::Render");
		CHECK(ProfileFunctionName("bool Melaphyre::SceneRenderer::Render(Melaphyre::Scene&, const Melaphyre::SceneRendererOptions&)", "Render") == "SceneRenderer::Render");
		CHECK(ProfileFunctionName("__cdecl Melaphyre::SceneRenderer::SceneRenderer(const struct Melaphyre::SceneRendererSpecification &)", "SceneRenderer") == "SceneRenderer::SceneRenderer");
		CHECK(ProfileFunctionName("Melaphyre::SceneRenderer::~SceneRenderer()", "~SceneRenderer") == "SceneRenderer::~SceneRenderer");
		CHECK(ProfileFunctionName("void Melaphyre::Pool<T>::Grow(size_t) [with T = int]", "Grow") == "Pool<T>::Grow");
		CHECK(ProfileFunctionName("void Melaphyre::Pool<std::pair<int, float> >::Grow()", "Grow") == "Pool<std::pair<int, float> >::Grow");
		CHECK(ProfileFunctionName("void FreeFunction(int)", "FreeFunction") == "FreeFunction");
		CHECK(ProfileFunctionName("something unexpected", "Name") == "Name");
	}

	TEST_CASE("Profiler: a source file's module gives its scopes' category")
	{
		CHECK(ProfileCategoryFromFile("J:\\Engine\\Melaphyre\\src\\Melaphyre\\Physics\\PhysicsScene.cpp") == ProfileCategory::Physics);
		CHECK(ProfileCategoryFromFile("/home/me/Melaphyre/src/Melaphyre/Renderer/SceneRenderer.cpp") == ProfileCategory::Rendering);
		CHECK(ProfileCategoryFromFile("Melaphyre/src/Platform/Vulkan/VulkanGraphicsDevice.cpp") == ProfileCategory::Rendering);
		CHECK(ProfileCategoryFromFile("Melaphyre-Editor/src/Panels/HierarchyPanel.cpp") == ProfileCategory::Editor);
		CHECK(ProfileCategoryFromFile("Melaphyre/src/Melaphyre/Scripting/ScriptSystem.cpp") == ProfileCategory::Scripts);
		CHECK(ProfileCategoryFromFile("Melaphyre/src/Melaphyre/Core/Application.cpp") == ProfileCategory::Other);
	}

	TEST_CASE("Profiler: category, kind and unit names round-trip")
	{
		for (size_t index = 0; index < ProfileCategoryCount; index++)
		{
			const ProfileCategory category = static_cast<ProfileCategory>(index);
			CHECK(ProfileCategoryFromName(ProfileCategoryName(category)) == category);
		}
		CHECK(ProfileScopeKindFromName(ProfileScopeKindName(ProfileScopeKind::Gpu)) == ProfileScopeKind::Gpu);
		CHECK(ProfileCounterUnitFromName("Bytes") == ProfileCounterUnit::Bytes);
		CHECK(ProfileGpuStateFromName("Pending") == ProfileGpuState::Pending);
		CHECK_FALSE(ProfileCategoryFromName("Nope").has_value());
	}
}
