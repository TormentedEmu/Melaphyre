#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <spdlog/spdlog.h>
#include <spdlog/fmt/ranges.h> // fmt::join; Windows builds get it through spdlog's wide-character support
#include <spdlog/fmt/std.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	struct LogSpecification
	{
		// Stem of the log file name: <LogDirectory>/<ApplicationName>.log
		std::string ApplicationName = "Melaphyre";
		// Colored console output. Dist builds never log to the console.
		bool ConsoleOutput = true;
		LogLevel ConsoleLevel = LogLevel::Trace;
		// Rotating log file. Each run starts a new file; the previous ones are kept as
		// <ApplicationName>.1.log, <ApplicationName>.2.log, ...
		bool FileOutput = true;
		std::filesystem::path LogDirectory; // empty: FileSystem::GetUserLogDirectory()
		// With FileOutput: this exact file instead (the --log-file option), emptied at the start and
		// never rotated; its folder is created. Empty: <LogDirectory>/<ApplicationName>.log.
		std::filesystem::path FilePath;
		size_t MaxFileSize = 16 * 1024 * 1024;
		size_t MaxFiles = 4;
		// Capacity of the in-memory LogBuffer (entries).
		size_t BufferCapacity = 8192;
	};

	// The engine ("Core") and client ("App") loggers. Init() and Shutdown() run on the main thread,
	// before and after everything else; the loggers themselves are thread-safe. Messages logged
	// before Init() or after Shutdown() are discarded.
	class Log
	{
	public:
		static void Init(const LogSpecification& specification = {});
		static void Shutdown();
		static void Flush();
		static bool IsInitialized() { return s_CoreLogger != nullptr; }

		static spdlog::logger* GetCoreLogger() { return s_CoreLogger.get(); }
		static spdlog::logger* GetClientLogger() { return s_ClientLogger.get(); }
		// The in-memory buffer every logger writes to; null before Init().
		static const Ref<LogBuffer>& GetBuffer() { return s_Buffer; }
		// The current log file; empty when file logging is disabled or failed.
		static const std::filesystem::path& GetLogFilePath() { return s_LogFilePath; }
		// Where an application of this name logs by default: <user log directory>/<name>.log, the name
		// made safe as a file name (FileSystem::GetUserLogDirectory per operating system); nullopt when
		// the system has no user log directory.
		static std::optional<std::filesystem::path> GetDefaultFilePath(std::string_view applicationName);

		template<typename... Args>
		static void Write(spdlog::logger* logger, spdlog::level::level_enum level, spdlog::format_string_t<Args...> format, Args&&... args)
		{
			if (logger)
				logger->log(level, format, std::forward<Args>(args)...);
		}
	private:
		static Ref<spdlog::logger> s_CoreLogger;
		static Ref<spdlog::logger> s_ClientLogger;
		static Ref<LogBuffer> s_Buffer;
		static std::filesystem::path s_LogFilePath;
	};

}

// Engine log macros
#define MP_CORE_TRACE(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetCoreLogger(), ::spdlog::level::trace, __VA_ARGS__)
#define MP_CORE_INFO(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetCoreLogger(), ::spdlog::level::info, __VA_ARGS__)
#define MP_CORE_WARN(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetCoreLogger(), ::spdlog::level::warn, __VA_ARGS__)
#define MP_CORE_ERROR(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetCoreLogger(), ::spdlog::level::err, __VA_ARGS__)
#define MP_CORE_CRITICAL(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetCoreLogger(), ::spdlog::level::critical, __VA_ARGS__)

// Client log macros
#define MP_TRACE(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetClientLogger(), ::spdlog::level::trace, __VA_ARGS__)
#define MP_INFO(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetClientLogger(), ::spdlog::level::info, __VA_ARGS__)
#define MP_WARN(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetClientLogger(), ::spdlog::level::warn, __VA_ARGS__)
#define MP_ERROR(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetClientLogger(), ::spdlog::level::err, __VA_ARGS__)
#define MP_CRITICAL(...) ::Melaphyre::Log::Write(::Melaphyre::Log::GetClientLogger(), ::spdlog::level::critical, __VA_ARGS__)

// Formatting for glm and UUID. Vectors print as "(x, y, z)", quaternions as "(x, y, z, w)" and
// matrices row by row as "[(m00, m01, ...), (m10, ...), ...]". Format specifications apply to
// every component: fmt::format("{:.2f}", glm::vec3(1.0f)) is "(1.00, 1.00, 1.00)".

template<glm::length_t L, typename T, glm::qualifier Q>
struct fmt::formatter<glm::vec<L, T, Q>> : fmt::formatter<T>
{
	template<typename FormatContext>
	auto format(const glm::vec<L, T, Q>& vector, FormatContext& context) const
	{
		auto out = context.out();
		*out++ = '(';
		for (glm::length_t i = 0; i < L; i++)
		{
			if (i > 0)
			{
				*out++ = ',';
				*out++ = ' ';
			}
			context.advance_to(out);
			out = fmt::formatter<T>::format(vector[i], context);
		}
		*out++ = ')';
		return out;
	}
};

template<typename T, glm::qualifier Q>
struct fmt::formatter<glm::qua<T, Q>> : fmt::formatter<T>
{
	template<typename FormatContext>
	auto format(const glm::qua<T, Q>& quaternion, FormatContext& context) const
	{
		const T components[4] = { quaternion.x, quaternion.y, quaternion.z, quaternion.w };
		auto out = context.out();
		*out++ = '(';
		for (int i = 0; i < 4; i++)
		{
			if (i > 0)
			{
				*out++ = ',';
				*out++ = ' ';
			}
			context.advance_to(out);
			out = fmt::formatter<T>::format(components[i], context);
		}
		*out++ = ')';
		return out;
	}
};

template<glm::length_t C, glm::length_t R, typename T, glm::qualifier Q>
struct fmt::formatter<glm::mat<C, R, T, Q>> : fmt::formatter<T>
{
	template<typename FormatContext>
	auto format(const glm::mat<C, R, T, Q>& matrix, FormatContext& context) const
	{
		auto out = context.out();
		*out++ = '[';
		for (glm::length_t row = 0; row < R; row++)
		{
			if (row > 0)
			{
				*out++ = ',';
				*out++ = ' ';
			}
			*out++ = '(';
			for (glm::length_t column = 0; column < C; column++)
			{
				if (column > 0)
				{
					*out++ = ',';
					*out++ = ' ';
				}
				context.advance_to(out);
				out = fmt::formatter<T>::format(matrix[column][row], context);
			}
			*out++ = ')';
		}
		*out++ = ']';
		return out;
	}
};

template<>
struct fmt::formatter<Melaphyre::UUID> : fmt::formatter<uint64_t>
{
	template<typename FormatContext>
	auto format(const Melaphyre::UUID& uuid, FormatContext& context) const
	{
		return fmt::formatter<uint64_t>::format(static_cast<uint64_t>(uuid), context);
	}
};
