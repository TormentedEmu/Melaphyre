#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "TestUtils.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <thread>

namespace {

	// The test executable doubles as a child process for the Process tests:
	//   Melaphyre-Tests --mp-test-child <exit code> <stdout text> <stderr text>
	//   Melaphyre-Tests --mp-test-child big <bytes>   (writes <bytes> to stdout and to stderr)
	//   Melaphyre-Tests --mp-test-child sleep <ms>
	//   Melaphyre-Tests --mp-test-child cwd           (prints the working directory)
	int RunTestChild(int argc, char** argv)
	{
		const std::string_view mode = argc >= 3 ? std::string_view(argv[2]) : std::string_view();
		if (mode == "big" && argc >= 4)
		{
			const long bytes = std::atol(argv[3]);
			for (long i = 0; i < bytes; i++)
			{
				std::fputc('o', stdout);
				std::fputc('e', stderr);
			}
			std::fflush(stdout);
			std::fflush(stderr);
			return 0;
		}
		if (mode == "sleep" && argc >= 4)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(std::atol(argv[3])));
			return 0;
		}
		if (mode == "cwd")
		{
			std::fputs(std::filesystem::current_path().generic_string().c_str(), stdout);
			std::fflush(stdout);
			return 0;
		}

		if (argc < 5)
			return 100;
		std::fputs(argv[3], stdout);
		std::fputs(argv[4], stderr);
		std::fflush(stdout);
		std::fflush(stderr);
		return std::atoi(argv[2]);
	}

}

int main(int argc, char** argv)
{
	if (argc >= 2 && std::string_view(argv[1]) == Melaphyre::Tests::ChildProcessFlag)
		return RunTestChild(argc, argv);

	Melaphyre::Tests::SetExecutablePath(argv[0]);

	// Tests log into the in-memory buffer only: console output would drown doctest's report and the
	// log file would grow with every run.
	Melaphyre::LogSpecification logSpecification;
	logSpecification.ApplicationName = "Melaphyre-Tests";
	logSpecification.ConsoleOutput = false;
	logSpecification.FileOutput = false;
	Melaphyre::Log::Init(logSpecification);
	Melaphyre::RegisterAllComponents();

	doctest::Context context;
	context.applyCommandLine(argc, argv);
	const int result = context.run();

	Melaphyre::Log::Shutdown();
	return result;
}
