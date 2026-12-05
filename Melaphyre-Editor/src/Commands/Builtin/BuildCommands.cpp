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
									  .Required("passed", Schema::Boolean())
									  .Required("exitCode", Schema::Integer())
									  .Required("frames", Schema::Integer())
									  .Required("timedOut", Schema::Boolean())
									  .Required("log", Schema::Array(Schema::String()));
			return Schema::Object()
				.Required("executable", Schema::String())
				.Required("outputDir", Schema::String())
				.Required("sizeBytes", Schema::Integer())
				.Required("durationSeconds", Schema::Number())
				.Required("configuration", Schema::Enum({ "Dist", "Release", "Debug" }))
				.Required("fileCount", Schema::Integer())
				.Required("plugins", Schema::Array(Schema::String()))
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
						 "`clean` empties only such an earlier export. With `verify` the exported game runs headless for `verifyFrames` frames; a non-zero exit "
						 "code fails with BuildVerificationFailed and the game's log. Save the scene first: the export reads the project's files. "
						 "Runs synchronously (the editor waits).")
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
				CommandError error = CommandError::Make(ToErrorCode(failure.Kind), fmt::format("The export failed: {}", report.GetError()));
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
					fmt::format("The exported game failed its headless run ({})", verification.Run.TimedOut ? std::string("timed out") : fmt::format("exit code {}", verification.Run.ExitCode)),
					"Read data.log for the game's errors, fix them, and export again.");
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
			.Summary("Starts an exported game (default: the last build.export of this session), detached or waiting for it with its output.")
			.Description("Only games made by build.export run (their folder holds `.melaphyre-export`). Without `wait` the game starts detached and the result has its "
						 "`pid`; with `wait` the editor waits up to `timeoutSeconds` and returns the exit code and the output (pass `[\"--headless\", \"--frames\", \"120\"]` "
						 "or `[\"--test\", \"--headless\"]` for automated checks).")
			.Params(Schema::Object()
					.Property("executable", Schema::String().MinLength(1).MaxLength(4096).Description("Absolute path of the exported game's executable."))
					.Property("args", Schema::Array(Schema::String().MaxLength(4096)).MaxItems(64).Description("Command-line arguments for the game."))
					.Property("wait", Schema::Boolean().Default(false))
					.Property("timeoutSeconds", Schema::Number().Range(1, 3600).Default(300)))
			.Result(Schema::Object()
					.Required("executable", Schema::String())
					.Property("pid", Schema::Integer().Description("Without wait."))
					.Property("exitCode", Schema::Integer().Description("With wait."))
					.Property("timedOut", Schema::Boolean())
					.Property("output", Schema::Array(Schema::String())))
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
				MP_INFO("Started '{}' (process {})", PathText(executable), static_cast<uint64_t>(*process));
				return result;
			}

			const auto timeout = std::chrono::seconds(static_cast<int64_t>(std::ceil(context.GetNumber("timeoutSeconds"))));
			Result<GameRunResult> run = GameExporter::RunGame(executable, arguments, timeout);
			if (run.IsError())
				return CommandError::Make(ErrorCode::IoError, fmt::format("'{}' could not be started: {}", PathText(executable), run.GetError()));
			result["exitCode"] = run->ExitCode;
			result["timedOut"] = run->TimedOut;
			result["output"] = run->Log;
			return result;
		});
	}

}
