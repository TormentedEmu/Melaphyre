#pragma once

#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace Melaphyre {

	// The editor's command line (Docs/Design/RemoteControl.md §7.1):
	//   Melaphyre-Editor [--project <dir> | --new-project <dir> [--template Empty|3DStarter|3DPlatformer] [--name N]]
	//                    [--headless] [--serve] [--port N] [--exec file.json] [--exec-output file.json]
	//                    [--idle-timeout S] [--parent-pid PID] [--no-rpc] [--max-message-mb N]
	//                    [--dump-commands file.json] [--dump-commands-md file.md]
	struct EditorOptions
	{
		std::filesystem::path Project;
		std::filesystem::path NewProject;
		std::string Template = "3DStarter";
		std::string Name;
		bool Headless = false;
		bool Serve = false;  // headless: serve RPC; the windowed editor serves unless NoRpc
		bool NoRpc = false;
		uint16_t Port = 0;
		std::filesystem::path Exec;
		std::filesystem::path ExecOutput; // empty: stdout
		std::optional<double> IdleTimeoutSeconds;
		std::optional<ProcessID> ParentPid;
		size_t MaxMessageBytes = 32ull * 1024 * 1024;
		std::filesystem::path DumpCommands;
		std::filesystem::path DumpCommandsMarkdown;

		// Declares the options on `commandLine` (before it parses).
		static void Declare(CommandLine& commandLine);
		// Reads the parsed options; errors name the option.
		static Result<EditorOptions> Read(const CommandLine& commandLine);
	};

	// Exit codes of the editor process.
	namespace EditorExitCode {

		inline constexpr int Success = 0;
		inline constexpr int ExecFailed = 1;
		inline constexpr int InvalidArguments = 2;
		inline constexpr int ProjectError = 3;
		inline constexpr int ServerError = 4;
		inline constexpr int InternalError = 70;

	}

}
