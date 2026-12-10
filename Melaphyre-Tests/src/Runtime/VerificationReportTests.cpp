#include <doctest/doctest.h>

#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Engine/VerificationReport.h"

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <vector>

// The build identity and the verification report (Melaphyre/Engine/VerificationReport.h): what
// `--version` prints, what `--verify-report` writes, and how the exporter reads both back.

using namespace Melaphyre;

namespace {

	VerificationReport MakeReport()
	{
		VerificationReport report;
		report.Build = ReportedBuild::FromBuildInfo(GetBuildInfo());
		report.Game = "Space Rocks";
		report.StartScene = "Assets/Scenes/Main.scene";
		report.StartSceneLoaded = true;
		report.StartSceneName = "Main";
		report.Frames = 300;
		report.RequestedFrames = 300;
		report.ScriptFaults = 1;
		report.EngineErrors = 2;
		report.RuntimeFailures = 3;
		report.ValidationEnabled = true;
		report.ValidationMessages = 4;
		report.QuitRequested = true;
		report.QuitExitCode = 5;
		report.ExitCode = 6;
		return report;
	}

	// Removes the member at `path` ("build.identity") from the report's JSON text.
	std::string WithoutMember(const VerificationReport& report, std::string_view path)
	{
		nlohmann::ordered_json json = VerificationReportToJson(report);
		nlohmann::ordered_json* object = &json;
		std::string_view rest = path;
		for (size_t dot = rest.find('.'); dot != std::string_view::npos; dot = rest.find('.'))
		{
			object = &(*object)[std::string(rest.substr(0, dot))];
			rest.remove_prefix(dot + 1);
		}
		object->erase(std::string(rest));
		return json.dump();
	}

}

TEST_SUITE("Runtime")
{
	TEST_CASE("Build identity: this build reports a version, a configuration and a consistent identity")
	{
		const BuildInfo& info = GetBuildInfo();
		CHECK_FALSE(info.Version.empty());
		const bool configuration = info.Configuration == "Debug" || info.Configuration == "Release" || info.Configuration == "Dist";
		CHECK(configuration);
		// "<version>+<12 digits>[.dirty.<12 digits>]" with a revision, "<version>+unknown" without one.
		REQUIRE(info.Identity.starts_with(std::string(info.Version) + "+"));
		if (info.HasRevision())
		{
			CHECK(info.Commit.size() == 40);
			CHECK(info.Identity.substr(info.Version.size() + 1, 12).find_first_not_of("0123456789abcdef") == std::string_view::npos);
			CHECK(info.Dirty == !info.ChangesDigest.empty());
			if (info.Dirty)
				CHECK(info.Identity.ends_with(".dirty." + std::string(info.ChangesDigest)));
		}
		else
		{
			CHECK(info.Identity == std::string(info.Version) + "+unknown");
			CHECK_FALSE(info.Dirty);
		}
	}

	TEST_CASE("Build identity: --version lines round-trip and are found after log lines")
	{
		const std::string line = FormatVersionLine("Melaphyre-Runtime");
		CHECK(line.find('\n') == std::string::npos);
		const nlohmann::json json = nlohmann::json::parse(line);
		CHECK(json["product"] == "Melaphyre-Runtime");
		CHECK(json["identity"] == std::string(GetBuildInfo().Identity));

		Result<ReportedBuild> parsed = ParseVersionOutput("[12:00:00] Core: starting\r\n" + line + "\r\n\n");
		REQUIRE_MESSAGE(parsed.IsOk(), (parsed.IsOk() ? std::string() : parsed.GetError()));
		CHECK(parsed->Identity == GetBuildInfo().Identity);
		CHECK(parsed->Version == GetBuildInfo().Version);
		CHECK(parsed->Commit == GetBuildInfo().Commit);
		CHECK(parsed->Configuration == GetBuildInfo().Configuration);

		// A build without a revision reports "commit": null.
		BuildInfo unknown = GetBuildInfo();
		unknown.Commit = {};
		unknown.Dirty = false;
		unknown.Identity = "0.1.0+unknown";
		const std::string unknownLine = FormatVersionLine("Melaphyre-Runtime", unknown);
		CHECK(nlohmann::json::parse(unknownLine)["commit"].is_null());
		Result<ReportedBuild> unknownParsed = ParseVersionOutput(unknownLine);
		REQUIRE(unknownParsed.IsOk());
		CHECK(unknownParsed->Commit.empty());
		CHECK(unknownParsed->Identity == "0.1.0+unknown");

		// Old runtimes print a usage error or help text, never an identity.
		for (std::string_view output : { std::string_view(), std::string_view("Usage: Melaphyre-Runtime [options]\n"), std::string_view("{\"product\": \"x\"}\n"), std::string_view("{not json\n"), std::string_view("{\"identity\": 3}\n") })
		{
			INFO(output);
			CHECK(ParseVersionOutput(output).IsError());
		}
	}

	TEST_CASE("Verification report: written and read back unchanged")
	{
		const VerificationReport report = MakeReport();
		const std::string text = WriteVerificationReport(report);
		CHECK(text.ends_with("\n"));
		Result<VerificationReport> parsed = ParseVerificationReport(text);
		REQUIRE_MESSAGE(parsed.IsOk(), (parsed.IsOk() ? std::string() : parsed.GetError()));
		CHECK(parsed->Build.Identity == report.Build.Identity);
		CHECK(parsed->Build.Commit == report.Build.Commit);
		CHECK(parsed->Build.Dirty == report.Build.Dirty);
		CHECK(parsed->Build.Configuration == report.Build.Configuration);
		CHECK(parsed->Game == "Space Rocks");
		CHECK(parsed->StartScene == "Assets/Scenes/Main.scene");
		CHECK(parsed->StartSceneLoaded);
		CHECK(parsed->StartSceneName == "Main");
		CHECK(parsed->Frames == 300);
		CHECK(parsed->RequestedFrames == 300);
		CHECK(parsed->ScriptFaults == 1);
		CHECK(parsed->EngineErrors == 2);
		CHECK(parsed->RuntimeFailures == 3);
		CHECK(parsed->ValidationEnabled);
		CHECK(parsed->ValidationMessages == 4);
		CHECK(parsed->QuitRequested);
		CHECK(parsed->QuitExitCode == 5);
		CHECK(parsed->ExitCode == 6);
	}

	TEST_CASE("Verification report: an incomplete report is an error naming what is missing")
	{
		const VerificationReport report = MakeReport();
		const std::vector<std::string_view> members = { "fileVersion", "build", "build.identity", "build.commit", "build.dirty", "build.version", "build.configuration", "game",
			"startScene", "startScene.loaded", "startScene.reference", "startScene.name", "frames", "requestedFrames", "scriptFaults", "engineErrors", "runtimeFailures",
			"validation", "validation.enabled", "validation.messages", "quit", "quit.requested", "quit.exitCode", "exitCode" };
		for (std::string_view member : members)
		{
			INFO(member);
			Result<VerificationReport> parsed = ParseVerificationReport(WithoutMember(report, member));
			REQUIRE(parsed.IsError());
			CHECK(parsed.GetError().find(std::string(member)) != std::string::npos);
		}

		nlohmann::ordered_json json = VerificationReportToJson(report);
		json["frames"] = -1;
		CHECK(ParseVerificationReport(json.dump()).IsError());
		json = VerificationReportToJson(report);
		json["startScene"]["loaded"] = "yes";
		CHECK(ParseVerificationReport(json.dump()).IsError());
		json = VerificationReportToJson(report);
		json["fileVersion"] = 2;
		CHECK(ParseVerificationReport(json.dump()).GetError().find("file version 2") != std::string::npos);
		json = VerificationReportToJson(report);
		json["build"]["identity"] = "";
		CHECK(ParseVerificationReport(json.dump()).IsError());

		for (std::string_view text : { std::string_view(), std::string_view("[]"), std::string_view("{"), std::string_view("null") })
		{
			INFO(text);
			CHECK(ParseVerificationReport(text).IsError());
		}
		CHECK(ParseVerificationReport(std::string(MaxVerificationReportBytes + 1, ' ')).GetError().find("too large") != std::string::npos);
	}
}
