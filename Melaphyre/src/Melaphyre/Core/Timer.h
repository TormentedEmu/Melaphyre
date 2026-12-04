#pragma once

#include "Melaphyre/Core/Platform.h"

#include <cstdint>

namespace Melaphyre {

	// Measures elapsed time on the platform's monotonic high-resolution clock.
	class Timer
	{
	public:
		Timer() { Reset(); }

		void Reset() { m_Start = Platform::GetTimeNanoseconds(); }

		uint64_t ElapsedNanoseconds() const { return Platform::GetTimeNanoseconds() - m_Start; }
		float Elapsed() const { return static_cast<float>(static_cast<double>(ElapsedNanoseconds()) * 1e-9); }
		float ElapsedMillis() const { return static_cast<float>(static_cast<double>(ElapsedNanoseconds()) * 1e-6); }
	private:
		uint64_t m_Start = 0;
	};

}
