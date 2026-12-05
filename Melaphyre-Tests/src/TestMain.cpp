#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "TestUtils.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Engine/Engine.h"
#include "Plugins/DotNetTestEnvironment.h"
#include "Renderer/GpuTestEnvironment.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <thread>
#include <vector>

namespace {

	// The test executable doubles as a child process for the Process tests:
	//   Melaphyre-Tests --mp-test-child <exit code> <stdout text> <stderr text>
	//   Melaphyre-Tests --mp-test-child big <bytes>   (writes <bytes> to stdout and to stderr)
	//   Melaphyre-Tests --mp-test-child sleep <ms>
	//   Melaphyre-Tests --mp-test-child cwd           (prints the working directory)
	//   Melaphyre-Tests --mp-test-child stdin         (copies stdin to stdout, byte for byte)
	int RunTestChild(int argc, char** argv)
	{
		const std::string_view mode = argc >= 3 ? std::string_view(argv[2]) : std::string_view();
		if (mode == "stdin")
		{
			Melaphyre::Platform::SetBinaryStandardStreams();
			char buffer[4096];
			size_t count = 0;
			while ((count = std::fread(buffer, 1, sizeof(buffer), stdin)) > 0)
				std::fwrite(buffer, 1, count, stdout);
			std::fflush(stdout);
			return 0;
		}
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

	// Creates the shared GPU device when the run may include the GPU suite. doctest has no run-time
	// skip, so without a usable GPU the suite is excluded and reported as skipped (not passed); a
	// broken setup (for example a missing validation layer, or no GPU with MP_GPU_TESTS=require)
	// keeps the suite, whose tests then fail.
	void PrepareGpuTests(doctest::Context& context, int argc, char** argv)
	{
		using namespace Melaphyre::Tests;

		const std::vector<std::string_view> arguments(argv + 1, argv + argc);
		if (!MayRunGpuSuite(arguments))
			return;

		switch (GpuTestEnvironment::Initialize())
		{
			case GpuAvailability::Available:
				std::printf("[GPU] device: %s\n", GpuTestEnvironment::GetStatus().c_str());
				break;
			case GpuAvailability::Skipped:
				std::printf("[GPU] SKIPPED: %s\n", GpuTestEnvironment::GetStatus().c_str());
				context.addFilter("test-suite-exclude", "GPU*");
				break;
			case GpuAvailability::Failed:
				std::printf("[GPU] FAILED: %s\n", GpuTestEnvironment::GetStatus().c_str());
				break;
			case GpuAvailability::NotProbed:
				break;
		}
		std::fflush(stdout);
	}

	// Starts the .NET runtime when the run may include the DotNet suite (one runtime per process, shared
	// by its tests). A build without .NET support excludes the suite and reports it as skipped; a host
	// that fails to start keeps the suite, whose tests then fail.
	void PrepareDotNetTests(doctest::Context& context, int argc, char** argv)
	{
		using namespace Melaphyre::Tests;

		const std::vector<std::string_view> arguments(argv + 1, argv + argc);
		if (!MayRunSuite(arguments, DotNetSuiteName))
			return;

		switch (DotNetTestEnvironment::Initialize())
		{
			case DotNetAvailability::Available:
				std::printf("[DotNet] runtime: %s\n", DotNetTestEnvironment::GetStatus().c_str());
				break;
			case DotNetAvailability::Skipped:
				std::printf("[DotNet] SKIPPED: %s\n", DotNetTestEnvironment::GetStatus().c_str());
				context.addFilter("test-suite-exclude", "DotNet*");
				break;
			case DotNetAvailability::Failed:
				std::printf("[DotNet] FAILED: %s\n", DotNetTestEnvironment::GetStatus().c_str());
				break;
		}
		std::fflush(stdout);
	}

}

int main(int argc, char** argv)
{
	if (argc >= 2 && std::string_view(argv[1]) == Melaphyre::Tests::ChildProcessFlag)
		return RunTestChild(argc, argv);

	// A failing assert() in vendored code (ImGui, NVRHI) must end the run, not open a dialog.
	Melaphyre::Platform::DisableErrorDialogs();
	Melaphyre::Tests::SetExecutablePath(argv[0]);

	// Tests log into the in-memory buffer only: console output would drown doctest's report and the
	// log file would grow with every run.
	Melaphyre::LogSpecification logSpecification;
	logSpecification.ApplicationName = "Melaphyre-Tests";
	logSpecification.ConsoleOutput = false;
	logSpecification.FileOutput = false;
	Melaphyre::Log::Init(logSpecification);
	// No OS devices and no GPU by default: GPU tests create their own headless device.
	Melaphyre::EngineSpecification engine;
	engine.Headless = true;
	engine.Graphics = false;
	if (Melaphyre::Result<void> initialized = Melaphyre::Engine::Initialize(engine); initialized.IsError())
	{
		std::fprintf(stderr, "Engine initialization failed: %s\n", initialized.GetError().c_str());
		return 1;
	}

	doctest::Context context;
	context.applyCommandLine(argc, argv);
	PrepareGpuTests(context, argc, argv);
	PrepareDotNetTests(context, argc, argv);
	int result = context.run();

	// Objects a GPU test leaked are reported when the device is destroyed.
	if (!Melaphyre::Tests::GpuTestEnvironment::Shutdown() && result == 0)
		result = 1;

	Melaphyre::Engine::Shutdown();
	Melaphyre::Log::Shutdown();
	return result;
}
