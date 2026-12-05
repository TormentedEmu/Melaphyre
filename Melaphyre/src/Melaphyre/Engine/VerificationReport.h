#pragma once

#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/Result.h"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// A build identity as an executable reports it (`--version`, verification reports).
	struct ReportedBuild
	{
		std::string Version;
		std::string Commit; // empty: unknown
		bool Dirty = false;
		std::string Identity;
		std::string Configuration;

		static ReportedBuild FromBuildInfo(const BuildInfo& info);
	};

	// What `--version` of the engine's executables prints: one line of JSON,
	//   {"product":"Melaphyre-Runtime","version":"0.1.0","commit":"0cd0...","dirty":false,
	//    "identity":"0.1.0+0cd08afde924","configuration":"Dist"}
	// with "commit": null when the build has no revision. No newline at the end.
	std::string FormatVersionLine(std::string_view product, const BuildInfo& info = GetBuildInfo());
	// The identity in the output of `--version`: the last line that is such a JSON object (log lines
	// before it are skipped). An error when there is none.
	Result<ReportedBuild> ParseVersionOutput(std::string_view output);

	// What a verification run proves (Melaphyre-Runtime --verify-report <file>, Docs/Architecture.md
	// §4.16): the player writes it when the run ends, the exporter reads it. A run that crashed or a
	// runtime too old for the option leaves no report, which fails the verification.
	struct VerificationReport
	{
		static constexpr uint32_t CurrentFileVersion = 1;

		ReportedBuild Build;
		std::string Game;              // the project's name
		std::string StartScene;        // the reference the run started with (empty: none configured)
		bool StartSceneLoaded = false; // it was found, loaded and started
		std::string StartSceneName;    // the loaded scene's name
		uint64_t Frames = 0;           // frames the player ran with a running scene
		uint64_t RequestedFrames = 0;  // --frames (0: no limit)
		uint64_t ScriptFaults = 0;     // behaviour instances stopped by an error
		uint64_t EngineErrors = 0;     // error messages of the engine's logger (script faults included)
		uint64_t RuntimeFailures = 0;  // the player's own failures (start scene missing, ...)
		bool ValidationEnabled = false;
		uint64_t ValidationMessages = 0; // Vulkan and NVRHI validation messages (with ValidationEnabled)
		bool QuitRequested = false;      // the game called Application.Quit
		int32_t QuitExitCode = 0;
		int32_t ExitCode = 0; // the run's exit code
	};

	// The report as a JSON object (camelCase keys, "fileVersion": 1); the build member as --version
	// prints it, without "product".
	nlohmann::ordered_json VerificationReportToJson(const VerificationReport& report);
	// The report file: VerificationReportToJson as indented text, ending with a newline.
	std::string WriteVerificationReport(const VerificationReport& report);
	// Reads a report; an incomplete one (a missing or mistyped member) is an error that names the
	// member. Inputs larger than MaxVerificationReportBytes are refused.
	Result<VerificationReport> ParseVerificationReport(std::string_view text);
	inline constexpr size_t MaxVerificationReportBytes = 1024 * 1024;

}
