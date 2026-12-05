#include "mppch.h"
#include "Log.h"

#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <chrono>
#include <type_traits>
#include <vector>

namespace Melaphyre {

	Ref<spdlog::logger> Log::s_CoreLogger;
	Ref<spdlog::logger> Log::s_ClientLogger;
	Ref<LogBuffer> Log::s_Buffer;
	std::filesystem::path Log::s_LogFilePath;

	// spdlog opens files through its own file name type; it must be the native path encoding
	// (UTF-16 on Windows, enabled with SPDLOG_WCHAR_FILENAMES) so any user directory works.
	static_assert(std::is_same_v<spdlog::filename_t, std::filesystem::path::string_type>, "spdlog must use native file names (SPDLOG_WCHAR_FILENAMES on Windows)");

	namespace {

		// Log files: date, time, level and logger on every line.
		constexpr std::string_view FilePattern = "[%Y-%m-%d %T.%e] [%l] [%n] %v";

		spdlog::level::level_enum ToSpdlogLevel(LogLevel level)
		{
			switch (level)
			{
				case LogLevel::Trace: return spdlog::level::trace;
				case LogLevel::Debug: return spdlog::level::debug;
				case LogLevel::Info: return spdlog::level::info;
				case LogLevel::Warning: return spdlog::level::warn;
				case LogLevel::Error: return spdlog::level::err;
				case LogLevel::Critical: return spdlog::level::critical;
			}
			return spdlog::level::trace;
		}

		// File names derived from the application name must stay inside the log directory.
		std::string SanitizeFileStem(std::string_view name)
		{
			std::string stem;
			for (char character : name)
			{
				const bool forbidden = character == '/' || character == '\\' || character == ':' || character == '*' || character == '?' ||
					character == '"' || character == '<' || character == '>' || character == '|' || static_cast<unsigned char>(character) < 0x20;
				stem.push_back(forbidden ? '_' : character);
			}
			if (stem.empty() || stem == "." || stem == "..")
				stem = "Melaphyre";
			return stem;
		}

	}

	void Log::Init(const LogSpecification& specification)
	{
		if (IsInitialized())
		{
			MP_CORE_WARN("Log::Init() called while logging is already initialized; ignoring");
			return;
		}

		std::vector<spdlog::sink_ptr> sinks;

		s_Buffer = CreateRef<LogBuffer>(specification.BufferCapacity);
		sinks.push_back(s_Buffer);

#if !defined(MP_DIST)
		if (specification.ConsoleOutput)
		{
			auto consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
			consoleSink->set_pattern("%^[%T] %n: %v%$");
			consoleSink->set_level(ToSpdlogLevel(specification.ConsoleLevel));
			sinks.push_back(consoleSink);
		}
#endif

		std::string fileError;
		if (specification.FileOutput && !specification.FilePath.empty())
		{
			const std::filesystem::path& path = specification.FilePath;
			Result<void> created;
			if (path.has_parent_path())
				created = FileSystem::CreateDirectories(path.parent_path());
			if (!created)
			{
				fileError = created.GetError();
			}
			else
			{
				try
				{
					auto fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.native(), true);
					fileSink->set_pattern(std::string(FilePattern));
					sinks.push_back(fileSink);
					s_LogFilePath = path;
				}
				catch (const spdlog::spdlog_ex& error)
				{
					fileError = fmt::format("cannot open '{}': {}", path, error.what());
				}
			}
		}
		else if (specification.FileOutput)
		{
			std::filesystem::path directory = specification.LogDirectory;
			if (directory.empty())
			{
				Result<std::filesystem::path> userLogDirectory = FileSystem::GetUserLogDirectory();
				if (userLogDirectory)
					directory = *userLogDirectory;
				else
					fileError = userLogDirectory.GetError();
			}

			if (!directory.empty())
			{
				if (Result<void> created = FileSystem::CreateDirectories(directory); !created)
				{
					fileError = created.GetError();
				}
				else
				{
					const std::filesystem::path path = directory / (SanitizeFileStem(specification.ApplicationName) + ".log");
					try
					{
						auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(path.native(), specification.MaxFileSize, specification.MaxFiles, true);
						fileSink->set_pattern(std::string(FilePattern));
						sinks.push_back(fileSink);
						s_LogFilePath = path;
					}
					catch (const spdlog::spdlog_ex& error)
					{
						fileError = fmt::format("cannot open '{}': {}", path, error.what());
					}
				}
			}
		}

		s_CoreLogger = std::make_shared<spdlog::logger>("Core", sinks.begin(), sinks.end());
		s_ClientLogger = std::make_shared<spdlog::logger>("App", sinks.begin(), sinks.end());
		for (const Ref<spdlog::logger>& logger : { s_CoreLogger, s_ClientLogger })
		{
			logger->set_level(spdlog::level::trace);
			logger->flush_on(spdlog::level::warn);
			spdlog::register_logger(logger);
		}
		// Registered loggers are flushed periodically, so a crash loses at most this much output.
		spdlog::flush_every(std::chrono::seconds(1));

		if (!fileError.empty())
			MP_CORE_WARN("Logging to a file is disabled: {}", fileError);
		else if (!s_LogFilePath.empty())
			MP_CORE_TRACE("Logging to '{}'", s_LogFilePath);
	}

	std::optional<std::filesystem::path> Log::GetDefaultFilePath(std::string_view applicationName)
	{
		Result<std::filesystem::path> directory = FileSystem::GetUserLogDirectory();
		if (directory.IsError())
			return std::nullopt;
		return *directory / FileSystem::FromUTF8(SanitizeFileStem(applicationName) + ".log");
	}

	void Log::Shutdown()
	{
		if (!IsInitialized())
			return;

		Flush();
		// Stops the periodic flusher and unregisters the loggers.
		spdlog::shutdown();
		s_ClientLogger.reset();
		s_CoreLogger.reset();
		s_Buffer.reset();
		s_LogFilePath.clear();
	}

	void Log::Flush()
	{
		if (s_CoreLogger)
			s_CoreLogger->flush();
		if (s_ClientLogger)
			s_ClientLogger->flush();
	}

}
