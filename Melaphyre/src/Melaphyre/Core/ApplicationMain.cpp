#include "mppch.h"
#include "Application.h"

#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Debug/Instrumentor.h"

#include <cstdio>
#include <exception>
#include <optional>
#include <string>
#include <system_error>

// This translation unit refers to CreateApplication(), which only executables define, so nothing
// else in the engine may live here (tests link the engine without defining it).

namespace Melaphyre {

	namespace {

		[[noreturn]] void OnTerminate()
		{
			std::string reason = "std::terminate() was called";
			if (const std::exception_ptr exception = std::current_exception())
			{
				try
				{
					std::rethrow_exception(exception);
				}
				catch (const std::exception& error)
				{
					reason = fmt::format("Unhandled exception: {}", error.what());
				}
				catch (...)
				{
					reason = "Unhandled exception of a type not derived from std::exception";
				}
			}

			if (Log::IsInitialized())
			{
				MP_CORE_CRITICAL("{}", reason);
				Log::Flush();
			}
			else
			{
				fmt::print(stderr, "{}\n", reason);
				std::fflush(stderr);
			}
			Platform::Abort();
		}

	}

	int ApplicationMain(int argc, char** argv)
	{
		std::set_terminate(OnTerminate);
		Platform::DisableErrorDialogs();

		LogSpecification logSpecification;
		Result<std::filesystem::path> executable = FileSystem::GetExecutablePath();
		if (executable)
			logSpecification.ApplicationName = FileSystem::ToUTF8(executable->stem());
		// Logging starts before CreateApplication() declares the options, so the two that shape it are
		// looked up early (ParseApplicationCommandLine validates them with the rest). --help and
		// --version only print: they leave the console clean and the log files of real runs alone.
		if (IsInformationalCommandLine(argc, argv))
		{
			logSpecification.ConsoleOutput = false;
			logSpecification.FileOutput = false;
		}
		else if (std::optional<std::string> logFile = CommandLine::FindValueEarly(argc, argv, LogFileOptionName); logFile && !logFile->empty())
		{
			std::error_code error;
			logSpecification.FilePath = std::filesystem::absolute(FileSystem::FromUTF8(*logFile), error).lexically_normal();
		}
		Log::Init(logSpecification);
		if (!executable)
			MP_CORE_WARN("Cannot determine the executable path: {}", executable.GetError());
		MP_CORE_INFO("Melaphyre {} ({})", GetBuildInfo().Identity, GetBuildInfo().Configuration);

		// Profiling sessions (MP_ENABLE_PROFILING builds) are written next to the log file.
		[[maybe_unused]] const std::filesystem::path profileDirectory = Log::GetLogFilePath().parent_path();
		[[maybe_unused]] const std::string& applicationName = logSpecification.ApplicationName;

		int exitCode = 0;
		{
			MP_PROFILE_BEGIN_SESSION("Startup", profileDirectory / (applicationName + "-Startup.json"));
			ApplicationLaunch launch = CreateApplication({ argc, argv });
			MP_PROFILE_END_SESSION();

			exitCode = launch.ExitCode;
			if (launch.App)
			{
				MP_PROFILE_BEGIN_SESSION("Runtime", profileDirectory / (applicationName + "-Runtime.json"));
				launch.App->Run();
				MP_PROFILE_END_SESSION();

				MP_PROFILE_BEGIN_SESSION("Shutdown", profileDirectory / (applicationName + "-Shutdown.json"));
				// Layers may still set the exit code while they detach.
				launch.App->DetachAllLayers();
				exitCode = launch.App->GetExitCode();
				launch.App.reset();
				MP_PROFILE_END_SESSION();
			}
		}

		Log::Shutdown();
		return exitCode;
	}

}
