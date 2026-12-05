#pragma once

#include "Commands/Json.h"
#include "Commands/JsonSchema.h"
#include "Export/GameExporter.h"

#include "Melaphyre/Core/Result.h"

#include <string_view>

namespace Melaphyre {

	// The JSON side of the build.export command (Docs/Design/RemoteControl.md §5.14), so the command is
	// a few lines around GameExporter::Export:
	//
	//   Result<ExportOptions> options = ExportJson::ParseOptions(params);       // InvalidParams on error
	//   options->Assets = <the editor's EditorAssetManager>;
	//   ExportFailure failure;
	//   Result<ExportReport> report = GameExporter::Export(project, *options, &failure);
	//   if (report.IsError())       -> error named ExportErrorKindToString(failure.Kind) (NotAllowed,
	//                                  IoError, BuildFailed, Cancelled), data ExportJson::FailureData(...)
	//   if (!verification.Passed)   -> BuildVerificationFailed, data ExportJson::VerificationData(...)
	//   else                        -> ExportJson::Report(*report)
	class ExportJson
	{
	public:
		// The parameter schema: { outputDir: string, configuration?: "Dist"|"Release" = "Dist",
		// clean?: boolean = false, verify?: boolean = true, verifyFrames?: integer [1, 10000] = 120 }.
		static Schema ParameterSchema();
		// Options from parameters of that shape (outputDir absolute; the command layer validated the
		// schema, the checks here keep the function safe on its own). Errors name the parameter.
		static Result<ExportOptions> ParseOptions(const Json& params);

		// The result: { executable, outputDir, sizeBytes, durationSeconds, configuration, fileCount,
		// plugins, verification: { passed, exitCode, frames, timedOut, log } | null }. Paths are absolute
		// with '/' separators.
		static Json Report(const ExportReport& report);
		// Error data of a failed export: { step, detail, path?, log? } (BuildFailed's fields, RemoteControl.md §4).
		static Json FailureData(const ExportFailure& failure, std::string_view message);
		// Error data of a failed verification: { exitCode, timedOut, frames, log } (BuildVerificationFailed).
		static Json VerificationData(const ExportVerification& verification);
	};

}
