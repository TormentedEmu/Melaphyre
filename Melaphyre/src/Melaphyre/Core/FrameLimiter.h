#pragma once

#include <cstdint>
#include <functional>
#include <optional>

namespace Melaphyre {

	// Caps a loop to a number of frames per second (Application.targetFrameRate): EndFrame() waits
	// until one frame period after the previous frame ended. Deadlines advance by exactly one period, so
	// the average rate is exact; a frame that ends less than a period late keeps the schedule (the next
	// one waits less), one that ends later starts a new schedule instead of rushing frames to catch up.
	// Main thread only.
	class FrameLimiter
	{
	public:
		using ClockFn = std::function<uint64_t()>;         // monotonic time in nanoseconds
		using SleepUntilFn = std::function<void(uint64_t)>; // blocks until the clock reaches the value

		// Platform::GetTimeNanoseconds and Platform::SleepUntil.
		FrameLimiter();
		// Another clock (tests).
		FrameLimiter(ClockFn clock, SleepUntilFn sleepUntil);

		// Call once at the end of every frame. `framesPerSecond` <= 0 means no cap and forgets the
		// schedule; the first capped frame only starts one.
		void EndFrame(int32_t framesPerSecond);
		void Reset();
	private:
		ClockFn m_Clock;
		SleepUntilFn m_SleepUntil;
		std::optional<uint64_t> m_LastFrameEnd;
		uint64_t m_Period = 0;
	};

}
