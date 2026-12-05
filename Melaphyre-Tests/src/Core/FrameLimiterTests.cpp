#include <doctest/doctest.h>

#include "Melaphyre/Core/FrameLimiter.h"
#include "Melaphyre/Core/Platform.h"

#include <cstdint>
#include <vector>

using namespace Melaphyre;

namespace {

	// A manual clock: frames "take" whatever the test advances, sleeping jumps to the deadline.
	struct FakeClock
	{
		uint64_t Now = 1'000'000'000;
		std::vector<uint64_t> Sleeps; // deadlines slept until

		FrameLimiter MakeLimiter()
		{
			auto clock = [this] { return Now; };
			auto sleepUntil = [this](uint64_t deadline) {
				Sleeps.push_back(deadline);
				Now = deadline;
			};
			return FrameLimiter(clock, sleepUntil);
		}
	};

	constexpr uint64_t Milliseconds = 1'000'000;

}

TEST_SUITE("Core")
{
	TEST_CASE("FrameLimiter: waits one period after the previous frame ended")
	{
		FakeClock clock;
		FrameLimiter limiter = clock.MakeLimiter();
		const uint64_t start = clock.Now;
		limiter.EndFrame(50); // starts the schedule: no wait
		CHECK(clock.Sleeps.empty());

		clock.Now += 5 * Milliseconds; // a 5 ms frame
		limiter.EndFrame(50);
		REQUIRE(clock.Sleeps.size() == 1);
		CHECK(clock.Sleeps[0] == start + 20 * Milliseconds);

		clock.Now += 12 * Milliseconds;
		limiter.EndFrame(50);
		REQUIRE(clock.Sleeps.size() == 2);
		CHECK(clock.Sleeps[1] == start + 40 * Milliseconds);
	}

	TEST_CASE("FrameLimiter: a slightly late frame keeps the schedule, a long one starts over")
	{
		FakeClock clock;
		FrameLimiter limiter = clock.MakeLimiter();
		const uint64_t start = clock.Now;
		limiter.EndFrame(100); // 10 ms period

		clock.Now += 13 * Milliseconds; // 3 ms late: no wait, the next deadline stays on the grid
		limiter.EndFrame(100);
		CHECK(clock.Sleeps.empty());
		clock.Now += 2 * Milliseconds;
		limiter.EndFrame(100);
		REQUIRE(clock.Sleeps.size() == 1);
		CHECK(clock.Sleeps[0] == start + 20 * Milliseconds);

		clock.Now += 50 * Milliseconds; // far behind: no burst of frames to catch up
		const uint64_t lateEnd = clock.Now;
		limiter.EndFrame(100);
		CHECK(clock.Sleeps.size() == 1);
		clock.Now += 1 * Milliseconds;
		limiter.EndFrame(100);
		REQUIRE(clock.Sleeps.size() == 2);
		CHECK(clock.Sleeps[1] == lateEnd + 10 * Milliseconds);
	}

	TEST_CASE("FrameLimiter: no cap forgets the schedule and a new rate starts a new one")
	{
		FakeClock clock;
		FrameLimiter limiter = clock.MakeLimiter();
		limiter.EndFrame(60);
		clock.Now += 1 * Milliseconds;
		limiter.EndFrame(-1);
		limiter.EndFrame(0);
		CHECK(clock.Sleeps.empty());

		limiter.EndFrame(60); // starts again
		CHECK(clock.Sleeps.empty());
		clock.Now += 1 * Milliseconds;
		limiter.EndFrame(30); // another rate: starts again
		CHECK(clock.Sleeps.empty());
		const uint64_t start = clock.Now;
		limiter.EndFrame(30);
		REQUIRE(clock.Sleeps.size() == 1);
		CHECK(clock.Sleeps[0] == start + 1'000'000'000ull / 30);
	}

	TEST_CASE("Platform: SleepUntil returns at once for a deadline in the past")
	{
		const uint64_t before = Platform::GetTimeNanoseconds();
		Platform::SleepUntil(0);
		Platform::SleepUntil(before);
		// A short wait reaches its deadline (no upper bound is checked: machines may be busy).
		const uint64_t deadline = Platform::GetTimeNanoseconds() + 2 * Milliseconds;
		Platform::SleepUntil(deadline);
		CHECK(Platform::GetTimeNanoseconds() >= deadline);
	}
}
