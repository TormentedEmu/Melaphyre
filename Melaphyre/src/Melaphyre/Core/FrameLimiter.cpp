#include "mppch.h"
#include "FrameLimiter.h"

#include "Melaphyre/Core/Platform.h"

namespace Melaphyre {

	FrameLimiter::FrameLimiter()
		: FrameLimiter(&Platform::GetTimeNanoseconds, &Platform::SleepUntil)
	{
	}

	FrameLimiter::FrameLimiter(ClockFn clock, SleepUntilFn sleepUntil)
		: m_Clock(std::move(clock)), m_SleepUntil(std::move(sleepUntil))
	{
	}

	void FrameLimiter::EndFrame(int32_t framesPerSecond)
	{
		if (framesPerSecond <= 0)
		{
			Reset();
			return;
		}

		const uint64_t period = 1'000'000'000ull / static_cast<uint64_t>(framesPerSecond);
		const uint64_t now = m_Clock();
		if (!m_LastFrameEnd || period != m_Period)
		{
			m_Period = period;
			m_LastFrameEnd = now;
			return;
		}

		const uint64_t deadline = *m_LastFrameEnd + period;
		if (now < deadline)
		{
			m_SleepUntil(deadline);
			m_LastFrameEnd = deadline;
		}
		else if (now - deadline < period)
			m_LastFrameEnd = deadline;
		else
			m_LastFrameEnd = now;
	}

	void FrameLimiter::Reset()
	{
		m_LastFrameEnd.reset();
		m_Period = 0;
	}

}
