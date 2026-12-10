#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Engine/VerificationReport.h"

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
		// Ships the .NET runtime with a game that has C# plugins (about 80 MB), so players need not install it.
		bool BundleDotNet = false;
		// Runs the exported game headless for VerifyFrames frames afterwards.
		bool Verify = true;
		uint32_t VerifyFrames = 120; // 1 to GameExporter::MaxVerifyFrames
		std::chrono::seconds VerifyTimeout = std::chrono::seconds(300);
		// The project's open asset database (the editor's): its registry is written as is and its import
		// cache provides the cooked artifacts (assets missing from it are imported). Null: the exporter scans
		// the project with an asset database of its own (asset importers must be registered:
		// Engine::Initialize).
		EditorAssetManager* Assets = nullptr;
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
		std::vector<std::string> Output; // what it printed (stdout, then stderr), the last MaxLogLines; Dist games print nothing
		// Its log (every message, in every configuration), the last MaxLogLines lines, when the run
		// captured it (GameRunOptions::CaptureLog).
		std::optional<std::vector<std::string>> Log;
	};

	struct GameRunOptions
	{
		std::chrono::seconds Timeout = std::chrono::seconds(300);
		// Pass --log-file <temporary file> (unless the arguments name a log file themselves) and return
		// the game's log in GameRunResult::Log. Games exported before --log-file existed reject it.
		bool CaptureLog = true;
	};

	// The verification of an export: a headless run that has to prove the game ran.
	struct ExportVerification
	{
		// The run exited with 0 in time, and its report (Melaphyre-Runtime --verify-report) is complete
		// and shows the same build identity and game, a loaded start scene, every requested frame and
		// no script faults, engine errors, runtime failures or validation messages.
		bool Passed = false;
		uint32_t Frames = 0; // requested
		GameRunResult Run;
		std::optional<VerificationReport> Report; // missing when the game wrote none (or an incomplete one)
		std::vector<std::string> Problems;        // why it failed; empty when Passed
	};

	// What one file of Assets/ takes in an exported game's archive: its cooked assets, or the file itself.
	struct ExportedAsset
	{
		std::string Path;
		AssetType Type = AssetType::None; // None: a file that is no asset
		uint64_t Bytes = 0;               // stored in the archive (compressed)
	};

	struct ExportReport
	{
		std::filesystem::path Executable;
		std::filesystem::path OutputDirectory;
		ExportConfiguration Configuration = ExportConfiguration::Dist;
		std::string Identity; // the build identity of the shipped runtime (the editor's own)
		uint64_t SizeBytes = 0;
		uint64_t FileCount = 0;
		double DurationSeconds = 0.0;
		// Game/Assets.mpak: the files it holds, the cooked assets, and its size.
		uint64_t ArchivedFiles = 0;
		uint64_t CookedAssets = 0;
		uint64_t ArchiveBytes = 0;
		std::vector<ExportedAsset> Assets; // every file of Assets/ in the archive, the largest first
		std::vector<std::string> Plugins; // built and shipped C# plugins
		std::string DotNetVersion;        // the .NET runtime shipped with them; empty: players install it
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
		std::string Step;           // "validate", "prepare", "runtime", "resources", "project", "shaders", "assets", "plugins", "verify"
		std::filesystem::path Path; // the file or folder concerned, if any
		std::string Log;            // build output (BuildFailed)
		std::string Hint;           // what to do about it, when there is something specific (a rebuild command)
	};

	// What .melaphyre-export says about an export (GameExporter::ReadMarker).
	struct ExportMarker
	{
		std::string Game;
		std::string Engine;   // the engine version
		std::string Identity; // the runtime's build identity; empty in exports made before build identities
		std::string Configuration;
	};

	// Produces a standalone game (Docs/Architecture.md §4.16):
	//
	//   <OutputDirectory>/
	//   ├─ <Game name>[.exe]           Melaphyre-Runtime, renamed (plus its shared libraries)
	//   ├─ Resources/                  engine resources (never Resources/Editor)
	//   ├─ DotNet/                     Melaphyre.ScriptCore + runtime config (only with plugins)
	//   ├─ Game/<Name>.mproj           the project file
	//   ├─ Game/Assets.mpak            package archive: AssetRegistry.yaml, Cooked/<handle>.mpa (import
	//   │                              artifacts), Library/ShaderCache/<handle>.mpshader (every surface
	//   │                              shader compiled: games never compile), and the asset folder's files
	//   │                              (no .meta files, no sources of fully cooked files); AssetPipeline.md §5
	//   ├─ Game/Library/Plugins/<P>/   C# plugins, built from source (Release)
	//   └─ .melaphyre-export           the marker that allows Clean and re-exports
	//
	// The runtime must come from the same sources as the editor: its build identity (`--version`) must
	// equal GetBuildInfo().Identity, or the export fails with BuildFailed before anything is written.
	// Then optionally runs the game headless (verification). Main thread (it may scan the project's assets).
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
		// The command that rebuilds the runtime of a configuration, for messages.
		static std::string GetRebuildCommand(ExportConfiguration configuration);
		// The build identity of a runtime executable: runs it with --version. An error when it cannot run
		// or reports none (a runtime from before build identities).
		static Result<ReportedBuild> QueryRuntimeBuild(const std::filesystem::path& runtime);

		// Runs an exported game (verification, build.run) in its folder and collects its output (and its
		// log with CaptureLog). Failing to start it is an error; a non-zero exit code or a timeout is a
		// result.
		static Result<GameRunResult> RunGame(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const GameRunOptions& options = {});
		// Reads the .melaphyre-export marker of an export folder.
		static Result<ExportMarker> ReadMarker(const std::filesystem::path& directory);
		// The file a game started with `arguments` logs to: the --log-file it is given (relative to its
		// folder), else <user log directory>/<executable name>.log. Empty without a user log directory.
		static std::optional<std::filesystem::path> GetLogFile(const std::filesystem::path& executable, const std::vector<std::string>& arguments);
	};

}
