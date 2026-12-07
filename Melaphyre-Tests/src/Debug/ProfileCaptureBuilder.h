#pragma once

#include "Melaphyre/Debug/ProfileTypes.h"

#include <cstdint>
#include <string_view>

namespace Melaphyre::Tests {

	// Builds captures by hand for analysis and file tests: scopes, frames whose main lane starts with the
	// frame scope, samples at millisecond offsets from the frame's start, and GPU passes.
	class ProfileCaptureBuilder
	{
	public:
		static constexpr int64_t Millisecond = 1'000'000;

		ProfileCapture Capture;

		ProfileCaptureBuilder()
		{
			Capture.Scopes.push_back(ProfileScopeInfo{ "Frame", ProfileCategory::Other, ProfileScopeKind::Code, {} });
			Capture.Threads = { "Main Thread", "Worker" };
			Capture.Application = "Tests";
			Capture.BuildIdentity = "0.0.0+test";
		}

		ProfileScopeId Scope(std::string_view name, ProfileCategory category, ProfileScopeKind kind = ProfileScopeKind::Code, std::string_view source = {})
		{
			Capture.Scopes.push_back(ProfileScopeInfo{ std::string(name), category, kind, std::string(source) });
			return static_cast<ProfileScopeId>(Capture.Scopes.size() - 1);
		}

		// A frame of `duration` nanoseconds after the previous one.
		ProfileFrame& Frame(int64_t duration)
		{
			ProfileFrame& frame = Capture.Frames.emplace_back();
			frame.Index = Capture.Frames.size() + 100;
			frame.Begin = m_Next;
			frame.End = m_Next + duration;
			m_Next = frame.End;
			ProfileLane& lane = frame.Lanes.emplace_back();
			lane.Thread = 0;
			lane.Samples.push_back(ProfileSample{ frame.Begin, frame.End, 0, FrameScopeId, 0, ProfileSampleFlags::None });
			return frame;
		}

		// A sample of the main lane from `begin` to `end` milliseconds after the frame's start.
		ProfileCaptureBuilder& Sample(ProfileFrame& frame, ProfileScopeId scope, int64_t begin, int64_t end, uint16_t depth, uint64_t context = 0)
		{
			frame.Lanes[0].Samples.push_back(ProfileSample{ frame.Begin + begin * Millisecond, frame.Begin + end * Millisecond, context, scope, depth, ProfileSampleFlags::None });
			return *this;
		}

		ProfileCaptureBuilder& Gpu(ProfileFrame& frame, ProfileScopeId scope, uint16_t depth, int64_t duration)
		{
			frame.GpuState = ProfileGpuState::Complete;
			frame.Gpu.push_back(ProfileGpuSample{ duration, scope, depth });
			return *this;
		}
	private:
		int64_t m_Next = 5'000 * Millisecond;
	};

}
