#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/Version.h"

#include <cstdio>

// The `melaphyre` command-line client. Phase 1 provides --version and --help; the remote-control
// subcommands (call, batch, start, stop, screenshot, mcp) arrive with the command layer
// (Docs/Architecture.md §4.15).

int main(int argc, char** argv)
{
	using namespace Melaphyre;

	CommandLine commandLine("melaphyre", "Command-line client for the Melaphyre editor.");
	commandLine.AddFlag("version", "Print the engine version and exit");

	if (Result<void> parsed = commandLine.Parse(argc, argv); parsed.IsError())
	{
		fmt::print(stderr, "melaphyre: {}\nRun 'melaphyre --help' for the list of options.\n", parsed.GetError());
		return 2;
	}

	if (commandLine.Has("help"))
	{
		fmt::print("{}", commandLine.GetHelpText());
		return 0;
	}
	if (commandLine.Has("version"))
	{
		fmt::print("melaphyre {}\n", VersionString);
		return 0;
	}
	if (!commandLine.GetPositionalArguments().empty())
	{
		fmt::print(stderr, "melaphyre: unknown command '{}'\nRun 'melaphyre --help' for the list of options.\n", commandLine.GetPositionalArguments().front());
		return 2;
	}

	fmt::print("{}", commandLine.GetHelpText());
	return 0;
}
