#pragma once

#include "Remote/RpcClient.h"
#include "Remote/SessionFile.h"

#include "Melaphyre/Core/Platform.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Melaphyre::Cli {

	// Exit codes of `melaphyre` (Docs/Design/RemoteControl.md §8.4).
	namespace ExitCode {

		inline constexpr int Success = 0;
		inline constexpr int EditorError = 1;
		inline constexpr int Usage = 2;
		inline constexpr int NoEditor = 3;
		inline constexpr int Timeout = 4;
		inline constexpr int AuthenticationFailed = 5;
		inline constexpr int ProtocolError = 6;

	}

	struct CliFailure
	{
		int ExitCode = ExitCode::NoEditor;
		std::string Message;
	};

	struct ConnectOptions
	{
		std::filesystem::path Project; // the project folder (resolved)
		std::optional<uint16_t> Port;  // --port/--token: connect without the session file
		std::string Token;
		bool AllowStart = true;        // start a headless editor when none answers
		bool Gui = false;              // start the windowed editor instead
		std::filesystem::path Editor;  // the editor executable (empty: next to melaphyre)
		std::chrono::seconds StartupTimeout{ 300 };
		std::optional<ProcessID> ParentPid; // the started editor exits with this process
		std::vector<std::string> ExtraEditorArguments;
	};

	struct Connection
	{
		RpcClient Client;
		EditorSession Session;
		bool Started = false; // this call started the editor
	};

	// Finds the project for commands without --project: $MELAPHYRE_PROJECT, else the nearest folder
	// (the working directory or a parent) with exactly one .mproj file.
	std::optional<std::filesystem::path> FindProject(const std::filesystem::path& start);
	// The project folder of a folder or .mproj path; an error when it holds no project.
	std::variant<std::filesystem::path, CliFailure> ResolveProject(const std::filesystem::path& path);
	// Melaphyre-Editor next to this executable, or $MELAPHYRE_EDITOR.
	std::filesystem::path DefaultEditorExecutable();

	// Connects to the project's editor (session file or --port/--token); starts one when none answers
	// and AllowStart is set.
	std::variant<Connection, CliFailure> ConnectToEditor(const ConnectOptions& options);
	// Starts an editor with `arguments` (headless unless options.Gui) and waits until it serves the
	// project whose session file appears in `projectDirectory`.
	std::variant<Connection, CliFailure> LaunchEditor(const ConnectOptions& options, const std::filesystem::path& projectDirectory, std::vector<std::string> arguments);

}
