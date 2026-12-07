#pragma once

#include "Melaphyre/Debug/Profiler.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace Melaphyre {

	// Gives a test the profiler to itself with a manual clock: everything is reset before and after,
	// and time only moves when the test calls Advance (any thread may read it).
	class ProfilerTestFixture
	{
	public:
		static constexpr int64_t Millisecond = 1'000'000;

		ProfilerTestFixture()
			: m_Collector(Profiler::GetCounterCollector()), m_Namer(Profiler::GetContextNamer())
		{
			Profiler::Reset();
			// The engine's counters and names (EngineProfiling) stay out of the test's frames.
			Profiler::SetCounterCollector(nullptr);
			Profiler::SetContextNamer(nullptr);
			s_Now.store(1'000 * Millisecond);
			Profiler::SetClock(&Now);
		}

		~ProfilerTestFixture()
		{
			Profiler::Reset();
			Profiler::SetCounterCollector(m_Collector);
			Profiler::SetContextNamer(m_Namer);
			Profiler::SetClock(nullptr);
		}

		ProfilerTestFixture(const ProfilerTestFixture&) = delete;
		ProfilerTestFixture& operator=(const ProfilerTestFixture&) = delete;

		// Moves the clock on by whole milliseconds.
		void Advance(int64_t milliseconds) { AdvanceNanoseconds(milliseconds * Millisecond); }
		static void AdvanceNanoseconds(int64_t nanoseconds) { s_Now.fetch_add(nanoseconds); }
		static int64_t Now() { return s_Now.load(); }
	private:
		std::function<void()> m_Collector;
		std::function<std::string(uint64_t)> m_Namer;
		static inline std::atomic<int64_t> s_Now = 0;
	};

	// The profiler reset before and after a test, with the real clock and the engine's counters and
	// entity names (EngineProfiling) kept: for tests of what the engine and editor record.
	class ProfilerResetScope
	{
	public:
		ProfilerResetScope() { Profiler::Reset(); }
		~ProfilerResetScope() { Profiler::Reset(); }

		ProfilerResetScope(const ProfilerResetScope&) = delete;
		ProfilerResetScope& operator=(const ProfilerResetScope&) = delete;
	};

}
