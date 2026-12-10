#include "Commands/Builtin/BuiltinCommands.h"

#include "Export/ExportJson.h"
#include "Export/GameExporter.h"

#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Project/Project.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cmath>

namespace Melaphyre::BuiltinCommands {

	namespace {

		ErrorCode ToErrorCode(ExportErrorKind kind)
		{
			switch (kind)
			{
				case ExportErrorKind::NotAllowed: return ErrorCode::NotAllowed;
				case ExportErrorKind::IoError: return ErrorCode::IoError;
				case ExportErrorKind::Cancelled: return ErrorCode::Cancelled;
				case ExportErrorKind::BuildFailed:
				case ExportErrorKind::None: return ErrorCode::BuildFailed;
			}
			return ErrorCode::BuildFailed;
		}

		std::string PathText(const std::filesystem::path& path)
		{
			std::string text = FileSystem::ToUTF8(path);
			std::replace(text.begin(), text.end(), '\\', '/');
			return text;
		}

		Schema ExportParams()
		{
			Schema params = ExportJson::ParameterSchema();
			params.Property("runtimeDirectory", Schema::String().MinLength(1).MaxLength(4096).Description("An engine build folder holding Melaphyre-Runtime to ship instead of the configuration's build next to the editor (custom engine builds); absolute."));
			return params;
		}

		Schema ExportResult()
		{
			Schema verification = Schema::Object()
									  .Required("passed", Schema::Boolean().Description("Exit code 0 and a complete report: same build identity and game, start scene loaded, every frame run, no script faults, engine errors, runtime failures or validation messages."))
									  .Required("exitCode", Schema::Integer())
									  .Required("frames", Schema::Integer().Description("Frames requested (verifyFrames)."))
									  .Required("framesRun", Schema::Integer().Nullable().Description("Frames the game ran with its scene, from its report."))
									  .Required("timedOut", Schema::Boolean())
									  .Required("problems", Schema::Array(Schema::String()).Description("Why the verification failed; empty when it passed."))
									  .Required("report", Schema::Object().AnyProperties().Nullable().Description("The game's verification report (Melaphyre-Runtime --verify-report): build, game, startScene {reference, loaded, name}, frames, requestedFrames, scriptFaults, engineErrors, runtimeFailures, validation {enabled, messages}, quit {requested, exitCode}, exitCode."))
									  .Required("log", Schema::Array(Schema::String()).Description("The game's log (every configuration logs, Dist only to its file), the last 1000 lines."))
									  .Required("output", Schema::Array(Schema::String()).Description("What the game printed (stdout, then stderr); Dist games print nothing."));
			return Schema::Object()
				.Required("executable", Schema::String())
				.Required("outputDir", Schema::String())
				.Required("sizeBytes", Schema::Integer())
				.Required("durationSeconds", Schema::Number())
				.Required("configuration", Schema::Enum({ "Dist", "Release", "Debug" }))
				.Required("identity", Schema::String().Description("The build identity of the shipped runtime: the editor's own (version+sources[.dirty.digest])."))
				.Required("fileCount", Schema::Integer())
				.Required("archiveBytes", Schema::Integer().Description("The game's asset archive (Game/Assets.mpak), part of sizeBytes."))
				.Required("assets", Schema::Object().Required("largest", Schema::Array(Schema::Object().Required("path", Schema::String()).Required("type", Schema::String()).Required("bytes", Schema::Integer())).Description("The files of Assets/ that take the most of the archive, compressed, at most 20.")).Required("byType", Schema::Array(Schema::Object().Required("type", Schema::String()).Required("files", Schema::Integer()).Required("bytes", Schema::Integer())).Description("Every kind of asset, the largest first (Other: files that are no assets).")).Description("What takes the space: where to start making the game smaller (asset.setImportSettings: Compression, MaxSize, MaxTriangles)."))
				.Required("plugins", Schema::Array(Schema::String()))
				.Required("dotNet", Schema::String().Nullable().Description("The version of the .NET runtime shipped with the plugins (bundleDotNet); null: players need it installed."))
				.Required("verification", verification.Nullable());
		}

		// build.run only starts exported games: the folder of the executable holds the export marker.
		std::optional<CommandError> CheckExportedGame(const std::filesystem::path& executable)
		{
			if (!executable.has_root_path())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' is not an absolute path", PathText(executable)));
			if (!FileSystem::Exists(executable) || FileSystem::IsDirectory(executable))
				return CommandError::Make(ErrorCode::NotFound, fmt::format("'{}' does not exist", PathText(executable)), "Export the game with build.export first.").WithData("path", PathText(executable));
			if (!FileSystem::Exists(executable.parent_path() / GameExporter::MarkerFileName))
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is not an exported game (its folder has no {})", PathText(executable), GameExporter::MarkerFileName), "build.run starts games made by build.export only.")
					.WithData("path", PathText(executable));
			return std::nullopt;
		}

	}

	void RegisterBuildCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "build.export", "Export the game")
			.Summary("Exports the open project as a standalone game (runtime, resources, assets, plugins) and verifies it with a headless run.")
			.Description("`outputDir` must be absolute and outside the project: a missing or empty folder, or an earlier export (it holds `.melaphyre-export`). "
						 "`clean` empties only such an earlier export. The runtime must be built from the editor's sources: a runtime whose build identity "
						 "(`Melaphyre-Runtime --version`) differs, or that has none, fails with BuildFailed naming both identities and the rebuild command. "
						 "With `verify` the exported game runs headless for `verifyFrames` frames and writes a verification report; the run passes only with "
						 "exit code 0 and a complete report (same build and game, start scene loaded, every frame run, no script faults, engine errors or "
						 "validation messages). Otherwise BuildVerificationFailed carries `problems`, the report and the game's log. Save the scene first: "
						 "the export reads the project's files. Runs synchronously (the editor waits).")
			.Params(ExportParams())
			.Result(ExportResult())
			.Flags(CommandFlags::RequiresProject | CommandFlags::Destructive)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::BuildFailed, ErrorCode::BuildVerificationFailed, ErrorCode::IoError, ErrorCode::NotAllowed, ErrorCode::Cancelled, ErrorCode::Unsupported })
			.Example("Export and verify", Json{ { "outputDir", "D:/Builds/MyGame" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			const Ref<Project>& project = editor.GetProject();
			EditorAssetManager* assets = editor.GetAssetManager();
			if (!assets)
				return CommandError::Make(ErrorCode::Unsupported, "The project's assets are read-only (an exported game cannot be exported again)");

			Result<ExportOptions> options = ExportJson::ParseOptions(params);
			if (options.IsError())
				return CommandError::Make(ErrorCode::InvalidParams, fmt::format("build.export: {}", options.GetError()));
			if (context.Has("runtimeDirectory"))
			{
				options->RuntimeDirectory = FileSystem::FromUTF8(context.GetString("runtimeDirectory"));
				if (!options->RuntimeDirectory.has_root_path())
					return CommandError::Make(ErrorCode::InvalidParams, fmt::format("runtimeDirectory must be an absolute path (got '{}')", context.GetString("runtimeDirectory")));
			}
			options->Assets = assets;
			if (editor.IsSceneDirty())
				MP_WARN("build.export: the open scene has unsaved changes; the export uses the saved files");

			ExportFailure failure;
			Result<ExportReport> report = GameExporter::Export(*project, *options, &failure);
			if (report.IsError())
			{
				CommandError error = CommandError::Make(ToErrorCode(failure.Kind), fmt::format("The export failed: {}", report.GetError()), failure.Hint);
				// A named local: a range-for over .items() of a temporary would dangle (AGENTS.md).
				const Json data = ExportJson::FailureData(failure, report.GetError());
				for (const auto& [key, value] : data.items())
					error.WithData(key, value);
				return error;
			}
			editor.SetLastExportExecutable(report->Executable);
			if (report->Verification && !report->Verification->Passed)
			{
				const ExportVerification& verification = *report->Verification;
				CommandError error = CommandError::Make(ErrorCode::BuildVerificationFailed,
					fmt::format("The exported game failed its verification: {}", fmt::join(verification.Problems, "; ")),
					"Read data.problems and data.log (the game's log), fix the cause, and export again.");
				const Json data = ExportJson::VerificationData(verification);
				for (const auto& [key, value] : data.items())
					error.WithData(key, value);
				error.WithData("executable", PathText(report->Executable));
				return error;
			}
			MP_INFO("Exported '{}' to {}", project->GetSettings().Name, PathText(report->OutputDirectory));
			return ExportJson::Report(*report);
		});

		CommandBuilder(registry, "build.run", "Run the exported game")
			.Summary("Starts an exported game (default: the last build.export of this session), detached or waiting for it with its log and output.")
			.Description("Only games made by build.export run (their folder holds `.melaphyre-export`). Without `wait` the game starts detached and the result has its "
						 "`pid` and `logFile`, where its log goes: `<user log directory>/<executable name>.log` (Windows `%LOCALAPPDATA%\\Melaphyre\\Logs`, "
						 "Linux `$XDG_STATE_HOME/Melaphyre/Logs` or `~/.local/state/Melaphyre/Logs`, macOS `~/Library/Logs/Melaphyre`) unless `args` pass "
						 "`--log-file`. With `wait` the editor waits up to `timeoutSeconds` and returns the exit code, `log` (the game's log, captured with "
						 "`--log-file`; the only output of a Dist game) and `output` (what it printed). Pass `[\"--headless\", \"--frames\", \"120\"]` or "
						 "`[\"--test\", \"--headless\"]` for automated checks.")
			.Params(Schema::Object()
					.Property("executable", Schema::String().MinLength(1).MaxLength(4096).Description("Absolute path of the exported game's executable."))
					.Property("args", Schema::Array(Schema::String().MaxLength(4096)).MaxItems(64).Description("Command-line arguments for the game."))
					.Property("wait", Schema::Boolean().Default(false))
					.Property("timeoutSeconds", Schema::Number().Range(1, 3600).Default(300)))
			.Result(Schema::Object()
					.Required("executable", Schema::String())
					.Property("pid", Schema::Integer().Description("Without wait."))
					.Property("logFile", Schema::String().Nullable().Description("Without wait: the file the game logs to (null when the system has no user log directory)."))
					.Property("exitCode", Schema::Integer().Description("With wait."))
					.Property("timedOut", Schema::Boolean())
					.Property("log", Schema::Array(Schema::String()).Nullable().Description("With wait: the game's log, the last 1000 lines (null for games exported before log capture)."))
					.Property("output", Schema::Array(Schema::String()).Description("With wait: what the game printed (stdout, then stderr); Dist games print nothing.")))
			.Errors({ ErrorCode::NotFound, ErrorCode::NotAllowed, ErrorCode::IoError, ErrorCode::Timeout })
			.Example("Verify the last export", Json{ { "args", Json::array({ "--headless", "--frames", "120" }) }, { "wait", true } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			std::filesystem::path executable = context.GetEditor().GetLastExportExecutable();
			if (context.Has("executable"))
				executable = FileSystem::FromUTF8(context.GetString("executable"));
			if (executable.empty())
				return CommandError::Make(ErrorCode::NotFound, "No game was exported in this session", "Pass executable, or run build.export first.");
			if (std::optional<CommandError> refused = CheckExportedGame(executable))
				return *refused;

			std::vector<std::string> arguments;
			for (const Json& argument : context.Param("args"))
				arguments.push_back(argument.get<std::string>());
			Json result = Json{ { "executable", PathText(executable) } };
			if (!context.GetBool("wait"))
			{
				Result<ProcessID> process = Process::Spawn(executable, arguments, executable.parent_path());
				if (process.IsError())
					return CommandError::Make(ErrorCode::IoError, fmt::format("'{}' could not be started: {}", PathText(executable), process.GetError()));
				result["pid"] = static_cast<uint64_t>(*process);
				const std::optional<std::filesystem::path> logFile = GameExporter::GetLogFile(executable, arguments);
				result["logFile"] = logFile ? Json(PathText(*logFile)) : Json(nullptr);
				MP_INFO("Started '{}' (process {})", PathText(executable), static_cast<uint64_t>(*process));
				return result;
			}

			GameRunOptions options;
			options.Timeout = std::chrono::seconds(static_cast<int64_t>(std::ceil(context.GetNumber("timeoutSeconds"))));
			// Exports from before build identities have a runtime that rejects --log-file.
			const Result<ExportMarker> marker = GameExporter::ReadMarker(executable.parent_path());
			options.CaptureLog = marker.IsOk() && !marker->Identity.empty();
			Result<GameRunResult> run = GameExporter::RunGame(executable, arguments, options);
			if (run.IsError())
				return CommandError::Make(ErrorCode::IoError, fmt::format("'{}' could not be started: {}", PathText(executable), run.GetError()));
			result["exitCode"] = run->ExitCode;
			result["timedOut"] = run->TimedOut;
			result["log"] = run->Log ? Json(*run->Log) : Json(nullptr);
			result["output"] = run->Output;
			return result;
		});
	}

}
