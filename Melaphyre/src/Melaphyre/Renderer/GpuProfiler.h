#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Debug/ProfileTypes.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class GraphicsDevice;

	// What the GPU profiler needs to know about the device's timestamps (GraphicsDeviceInfo).
	struct GpuTimestampSupport
	{
		std::string Device;
		// Valid bits of the graphics queue's timestamps (0: none) and nanoseconds per tick.
		uint32_t ValidBits = 0;
		float Period = 0.0f;
	};

	// GPU pass timings for the profiler (Docs/Design/Profiler.md §5): NVRHI timer queries around passes,
	// read back a few frames later without stalling and delivered to Profiler::DeliverGpuResults for the CPU
	// frame that recorded them.
	//
	//   GpuProfileScope pass(profiler, commandList, scope);   // around a pass, on an open command list
	//
	// A pass is timed only while the profiler records a frame and the device has timestamps. Queries of a
	// command list are read once an event query set after its submission says the GPU finished it (a timer
	// query polled before that could still report a previous use's values). The GraphicsDevice owns one,
	// tells it about every submission (OnExecuted) and resolves it at each BeginFrame. Main thread only.
	class GpuProfiler
	{
	public:
		// Queries the profiler keeps at most (NVRHI's pool holds MaxNvrhiTimerQueries).
		static constexpr uint32_t MaxQueries = 1000;
		static constexpr uint32_t MaxNvrhiTimerQueries = 1024;
		// NVRHI reads 32-bit timestamps: fewer valid bits would wrap within a frame.
		static constexpr uint32_t MinTimestampBits = 32;

		GpuProfiler(nvrhi::IDevice* device, const GpuTimestampSupport& support);
		~GpuProfiler();

		GpuProfiler(const GpuProfiler&) = delete;
		GpuProfiler& operator=(const GpuProfiler&) = delete;

		// Whether the GPU can time passes, and why not ("" when it can).
		bool IsSupported() const { return m_Supported; }
		const std::string& GetUnsupportedReason() const { return m_Reason; }
		// Whether the next pass would be timed (supported, the profiler records a frame).
		bool IsActive() const;

		// Starts timing a pass on an open command list; false when it is not timed (then EndPass must not be
		// called). Passes nest per command list.
		bool BeginPass(nvrhi::ICommandList* commandList, ProfileScopeId scope);
		void EndPass(nvrhi::ICommandList* commandList);

		// The device submitted these command lists: their passes are read once the GPU finished them.
		void OnExecuted(std::span<nvrhi::ICommandList* const> commandLists);
		// Reads what the GPU finished, without waiting, and delivers every frame whose passes are all in.
		void Resolve();
		// The GPU is idle (GraphicsDevice::WaitIdle): everything submitted can be read.
		void ResolveIdle();
		// The device is lost or going away: pending frames are delivered without GPU timings.
		void Abandon();

		// Queries in flight (tests).
		uint32_t GetPendingQueryCount() const;
	private:
		struct Pass
		{
			nvrhi::TimerQueryHandle Query;
			ProfileScopeId Scope = 0;
			uint16_t Depth = 0;
			uint64_t Frame = 0;
			bool Ended = false;
		};
		struct Recording
		{
			std::vector<Pass> Passes;
			std::vector<size_t> Open; // indices of passes begun and not ended
		};
		struct Batch
		{
			nvrhi::EventQueryHandle Event;
			std::vector<Pass> Passes;
		};
		struct FrameState
		{
			uint32_t Pending = 0; // passes not read yet
			bool Failed = false;  // a pass was lost: the frame gets no GPU timings
			std::vector<ProfileGpuSample> Samples;
		};

		nvrhi::TimerQueryHandle AcquireQuery();
		void ReleaseQuery(nvrhi::TimerQueryHandle query);
		// Reads a batch the GPU finished; its queries and event return to the pools.
		void ReadBatch(Batch& batch);
		void Drop(Pass& pass);
		void DeliverFinishedFrames();
	private:
		nvrhi::IDevice* m_Device = nullptr;
		bool m_Supported = false;
		bool m_ReportedExhaustion = false; // the pool ran out (warned once)
		std::string m_Reason;
		uint32_t m_QueryCount = 0; // created so far
		std::vector<nvrhi::TimerQueryHandle> m_FreeQueries;
		std::vector<nvrhi::EventQueryHandle> m_FreeEvents;
		std::unordered_map<nvrhi::ICommandList*, Recording> m_Recordings;
		std::deque<Batch> m_InFlight; // submission order
		std::map<uint64_t, FrameState> m_Frames;
	};

	// Times a pass for its lifetime (nothing when the profiler is null or does not time it).
	class GpuProfileScope
	{
	public:
		GpuProfileScope(GpuProfiler* profiler, nvrhi::ICommandList* commandList, ProfileScopeId scope)
			: m_CommandList(commandList)
		{
			if (profiler && profiler->BeginPass(commandList, scope))
				m_Profiler = profiler;
		}

		~GpuProfileScope()
		{
			if (m_Profiler)
				m_Profiler->EndPass(m_CommandList);
		}

		GpuProfileScope(const GpuProfileScope&) = delete;
		GpuProfileScope& operator=(const GpuProfileScope&) = delete;
	private:
		GpuProfiler* m_Profiler = nullptr;
		nvrhi::ICommandList* m_CommandList = nullptr;
	};

}
