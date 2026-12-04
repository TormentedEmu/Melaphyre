#include "mppch.h"
#include "Assert.h"

#include "Melaphyre/Core/Platform.h"

#include <cstdio>

namespace Melaphyre::Detail {

	bool OnAssertionFailed(AssertSource source, std::string_view condition, std::string_view message, std::string_view file, int line)
	{
		spdlog::logger* logger = source == AssertSource::Core ? Log::GetCoreLogger() : Log::GetClientLogger();
		if (logger)
		{
			if (message.empty())
				logger->critical("Assertion failed: {} ({}:{})", condition, file, line);
			else
				logger->critical("Assertion failed: {} ({}:{}): {}", condition, file, line, message);
			Log::Flush();
		}
		else
		{
			// The logging system is not running (before Log::Init() or after Log::Shutdown()), and
			// an assertion must never vanish without a trace.
			fmt::print(stderr, "Assertion failed: {} ({}:{}){}{}\n", condition, file, line, message.empty() ? "" : ": ", message);
			std::fflush(stderr);
		}

		if (Platform::IsDebuggerAttached())
			return true;

		Platform::Abort();
	}

}
