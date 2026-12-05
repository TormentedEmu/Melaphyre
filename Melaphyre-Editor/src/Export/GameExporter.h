#pragma once

#include "Melaphyre/Core/Result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class EditorAssetManager;
	class Project;

	// Which build of the engine an export ships (Docs/Architecture.md §3).
	enum class ExportConfiguration : uint8_t
	{
		Dist = 0, // optimized, no asserts, logs to file only: what players get
		Release,
		Debug
	};

	std::string_view ExportConfigurationToString(ExportConfiguration configuration);
	std::optional<ExportConfiguration> ExportConfigurationFromString(std::string_view text);

	// What build.export asks for (Docs/Design/RemoteControl.md §5.14).
	struct ExportOptions
	{
		// Where the game goes. It must not be inside the project nor contain it, and it must be empty,
		// missing or a previous export (marked with GameExporter::MarkerFileName).
		std::filesystem::path OutputDirectory;
		ExportConfiguration Configuration = ExportConfiguration::Dist;
		// The engine build to ship (Melaphyre-Runtime, Resources/, DotNet/); empty: the Configuration's
		// build next to the running executable (GameExporter::FindRuntimeDirectory).
		std::filesystem::path RuntimeDirectory;
		// Empties the folder of a previous export first (never a folder without the marker).
		bool Clean = false;
		// Runs the exported game headless for VerifyFrames frames afterwards.
		bool Verify = true;
		uint32_t VerifyFrames = 120; // 1 to GameExporter::MaxVerifyFrames
		std::chrono::seconds VerifyTimeout = std::chrono::seconds(300);
		// The project's open asset database (the editor's): its registry is written as is. Null: the
		// exporter scans the project with an asset database of its own (asset importers must be
		// registered: Engine::Initialize).
		const EditorAssetManager* Assets = nullptr;
		// Polled between steps and files; returning true stops the export (ExportErrorKind::Cancelled).
		std::function<bool()> IsCancelled;
		// Called when a step starts: its name and the fraction of the export done (0 to 1).
		std::function<void(std::string_view step, float progress)> OnProgress;
	};

	// A run of an exported game.
	struct GameRunResult
	{
		int ExitCode = -1;
		bool TimedOut = false;
		std::vector<std::string> Log; // its output lines (stdout, then stderr), the last MaxLogLines
	};

	struct ExportVerification
	{
		bool Passed = false; // exit code 0 within the timeout
		uint32_t Frames = 0;
		GameRunResult Run;
	};

	struct ExportReport
	{
		std::filesystem::path Executable;
		std::filesystem::path OutputDirectory;
		ExportConfiguration Configuration = ExportConfiguration::Dist;
		uint64_t SizeBytes = 0;
		uint64_t FileCount = 0;
		double DurationSeconds = 0.0;
		std::vector<std::string> Plugins; // built and shipped C# plugins
		// Empty when ExportOptions::Verify is off. A failed verification is part of a successful export:
		// callers report it (build.export: BuildVerificationFailed with the exit code and the log).
		std::optional<ExportVerification> Verification;
	};

	enum class ExportErrorKind : uint8_t
	{
		None = 0,
		NotAllowed,  // the output folder is unsafe (inside the project, not a previous export, ...)
		IoError,     // reading or writing files failed
		BuildFailed, // the runtime is missing, a plugin did not build, the registry could not be made
		Cancelled
	};

	std::string_view ExportErrorKindToString(ExportErrorKind kind);

	// Why an export failed, for callers that map failures to error codes (the command layer).
	struct ExportFailure
	{
		ExportErrorKind Kind = ExportErrorKind::None;
		std::string Step;           // "validate", "prepare", "runtime", "resources", "project", "assets", "registry", "plugins"
		std::filesystem::path Path; // the file or folder concerned, if any
		std::string Log;            // build output (BuildFailed)
	};

	// Produces a standalone game (Docs/Architecture.md §4.16):
	//
	//   <OutputDirectory>/
	//   ├─ <Game name>[.exe]           Melaphyre-Runtime, renamed (plus its shared libraries)
	//   ├─ Resources/                  engine resources (never Resources/Editor)
	//   ├─ DotNet/                     Melaphyre.ScriptCore + runtime config (only with plugins)
	//   ├─ Game/<Name>.mproj           the project file
	//   ├─ Game/AssetRegistry.yaml     every .meta file's content (atomic write)
	//   ├─ Game/Assets/...             every file under the asset folder (not the .meta files)
	//   ├─ Game/Library/Plugins/<P>/   C# plugins, built from source (Release)
	//   └─ .melaphyre-export           the marker that allows Clean and re-exports
	//
	// then optionally runs it headless (verification). Main thread (it may scan the project's assets).
	class GameExporter
	{
	public:
		static constexpr std::string_view MarkerFileName = ".melaphyre-export";
		static constexpr std::string_view GameFolderName = "Game";
		static constexpr uint32_t MaxVerifyFrames = 10'000;
		static constexpr size_t MaxLogLines = 1'000;

		// `failure` (optional) receives the kind and step of a failure.
		static Result<ExportReport> Export(const Project& project, const ExportOptions& options, ExportFailure* failure = nullptr);

		// <build>/bin/<Configuration>/ next to the running executable's configuration folder, when it holds
		// Melaphyre-Runtime; the error says how to build it.
		static Result<std::filesystem::path> FindRuntimeDirectory(ExportConfiguration configuration);
		// The runtime's file name in an engine build ("Melaphyre-Runtime.exe" on Windows).
		static std::string GetRuntimeFileName();
		// The game's executable file name: the game name made safe for every file system ("Game" when
		// nothing is left; never a name of the export's own folders), with ".exe" on Windows.
		static std::string GetExecutableName(std::string_view gameName);

		// Runs an exported game (verification, build.run) in its folder and collects its output. Failing
		// to start it is an error; a non-zero exit code or a timeout is a result.
		static Result<GameRunResult> RunGame(const std::filesystem::path& executable, const std::vector<std::string>& arguments, std::chrono::seconds timeout);
	};

}
