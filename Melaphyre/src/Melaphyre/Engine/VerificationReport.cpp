#include "mppch.h"
#include "VerificationReport.h"

#include <nlohmann/json.hpp>

#include <limits>

namespace Melaphyre {

	namespace {

		using OrderedJson = nlohmann::ordered_json;
		using Json = nlohmann::json;

		// Game names and scene references are user data: invalid UTF-8 is replaced rather than thrown on.
		std::string Dump(const OrderedJson& json, int indent)
		{
			return json.dump(indent, ' ', false, OrderedJson::error_handler_t::replace);
		}

		OrderedJson BuildToJson(const ReportedBuild& build)
		{
			OrderedJson json = OrderedJson::object();
			json["version"] = build.Version;
			json["commit"] = build.Commit.empty() ? OrderedJson(nullptr) : OrderedJson(build.Commit);
			json["dirty"] = build.Dirty;
			json["identity"] = build.Identity;
			json["configuration"] = build.Configuration;
			return json;
		}

		// The member `key` of `object`, or null when it is missing; `path` names it in errors.
		const Json* Find(const Json& object, std::string_view key)
		{
			const auto it = object.find(key);
			return it == object.end() ? nullptr : &*it;
		}

		Error Missing(std::string_view path, std::string_view type)
		{
			return Error("the member '{}' is missing or not {}", path, type);
		}

		Result<void> ReadString(const Json& object, std::string_view key, std::string_view path, std::string& out)
		{
			const Json* value = Find(object, key);
			if (!value || !value->is_string())
				return Missing(path, "a string");
			out = value->get_ref<const std::string&>();
			return {};
		}

		Result<void> ReadBool(const Json& object, std::string_view key, std::string_view path, bool& out)
		{
			const Json* value = Find(object, key);
			if (!value || !value->is_boolean())
				return Missing(path, "a boolean");
			out = value->get<bool>();
			return {};
		}

		Result<void> ReadCount(const Json& object, std::string_view key, std::string_view path, uint64_t& out)
		{
			const Json* value = Find(object, key);
			if (!value || !value->is_number_unsigned())
				return Missing(path, "a count");
			out = value->get<uint64_t>();
			return {};
		}

		Result<void> ReadInt32(const Json& object, std::string_view key, std::string_view path, int32_t& out)
		{
			const Json* value = Find(object, key);
			if (!value || !value->is_number_integer())
				return Missing(path, "an integer");
			const int64_t number = value->get<int64_t>();
			if (number < std::numeric_limits<int32_t>::min() || number > std::numeric_limits<int32_t>::max())
				return Error("the member '{}' is out of range ({})", path, number);
			out = static_cast<int32_t>(number);
			return {};
		}

		Result<const Json*> ReadObject(const Json& object, std::string_view key, std::string_view path)
		{
			const Json* value = Find(object, key);
			if (!value || !value->is_object())
				return Missing(path, "an object");
			return value;
		}

		// `prefix` names the object in errors ("build." in reports, "" for --version lines).
		Result<ReportedBuild> ReadBuild(const Json& object, std::string_view prefix)
		{
			ReportedBuild build;
			const std::string p(prefix);
			if (Result<void> read = ReadString(object, "version", p + "version", build.Version); read.IsError())
				return Error(read.GetError());
			if (const Json* commit = Find(object, "commit"); !commit || !(commit->is_string() || commit->is_null()))
				return Missing(p + "commit", "a string or null");
			else if (commit->is_string())
				build.Commit = commit->get_ref<const std::string&>();
			if (Result<void> read = ReadBool(object, "dirty", p + "dirty", build.Dirty); read.IsError())
				return Error(read.GetError());
			if (Result<void> read = ReadString(object, "identity", p + "identity", build.Identity); read.IsError())
				return Error(read.GetError());
			if (build.Identity.empty())
				return Error("the member '{}identity' is empty", prefix);
			if (Result<void> read = ReadString(object, "configuration", p + "configuration", build.Configuration); read.IsError())
				return Error(read.GetError());
			return build;
		}

	}

	ReportedBuild ReportedBuild::FromBuildInfo(const BuildInfo& info)
	{
		ReportedBuild build;
		build.Version = std::string(info.Version);
		build.Commit = std::string(info.Commit);
		build.Dirty = info.Dirty;
		build.Identity = std::string(info.Identity);
		build.Configuration = std::string(info.Configuration);
		return build;
	}

	std::string FormatVersionLine(std::string_view product, const BuildInfo& info)
	{
		OrderedJson json = OrderedJson::object();
		json["product"] = std::string(product);
		// A named local: a range-for over .items() of a temporary would dangle (AGENTS.md).
		const OrderedJson build = BuildToJson(ReportedBuild::FromBuildInfo(info));
		for (const auto& [key, value] : build.items())
			json[key] = value;
		return Dump(json, -1);
	}

	Result<ReportedBuild> ParseVersionOutput(std::string_view output)
	{
		// From the last line back: a Debug build may log to the console before printing.
		while (!output.empty())
		{
			const size_t start = output.find_last_of('\n', output.size() - 1);
			std::string_view line = start == std::string_view::npos ? output : output.substr(start + 1);
			output = start == std::string_view::npos ? std::string_view() : output.substr(0, start);
			while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
				line.remove_suffix(1);
			if (line.empty() || line.front() != '{' || line.size() > MaxVerificationReportBytes)
				continue;
			const Json json = Json::parse(line, nullptr, false);
			if (json.is_discarded() || !json.is_object() || !json.contains("identity"))
				continue;
			return ReadBuild(json, "");
		}
		return Error("the output holds no build identity (a JSON line with \"identity\")");
	}

	std::string WriteVerificationReport(const VerificationReport& report)
	{
		return Dump(VerificationReportToJson(report), 2) + "\n";
	}

	OrderedJson VerificationReportToJson(const VerificationReport& report)
	{
		OrderedJson json = OrderedJson::object();
		json["fileVersion"] = VerificationReport::CurrentFileVersion;
		json["build"] = BuildToJson(report.Build);
		json["game"] = report.Game;
		json["startScene"] = OrderedJson{
			{ "reference", report.StartScene },
			{ "loaded", report.StartSceneLoaded },
			{ "name", report.StartSceneName },
		};
		json["frames"] = report.Frames;
		json["requestedFrames"] = report.RequestedFrames;
		json["scriptFaults"] = report.ScriptFaults;
		json["engineErrors"] = report.EngineErrors;
		json["runtimeFailures"] = report.RuntimeFailures;
		json["validation"] = OrderedJson{ { "enabled", report.ValidationEnabled }, { "messages", report.ValidationMessages } };
		json["quit"] = OrderedJson{ { "requested", report.QuitRequested }, { "exitCode", report.QuitExitCode } };
		json["exitCode"] = report.ExitCode;
		return json;
	}

	Result<VerificationReport> ParseVerificationReport(std::string_view text)
	{
		if (text.size() > MaxVerificationReportBytes)
			return Error("the report is too large ({} bytes, at most {})", text.size(), MaxVerificationReportBytes);
		const Json json = Json::parse(text, nullptr, false);
		if (json.is_discarded() || !json.is_object())
			return Error("the report is not a JSON object");

		VerificationReport report;
		uint64_t fileVersion = 0;
		if (Result<void> read = ReadCount(json, "fileVersion", "fileVersion", fileVersion); read.IsError())
			return Error(read.GetError());
		if (fileVersion != VerificationReport::CurrentFileVersion)
			return Error("the report has file version {} (this editor reads {})", fileVersion, VerificationReport::CurrentFileVersion);

		Result<const Json*> build = ReadObject(json, "build", "build");
		if (build.IsError())
			return Error(build.GetError());
		Result<ReportedBuild> reportedBuild = ReadBuild(**build, "build.");
		if (reportedBuild.IsError())
			return Error(reportedBuild.GetError());
		report.Build = std::move(*reportedBuild);

		Result<const Json*> scene = ReadObject(json, "startScene", "startScene");
		if (scene.IsError())
			return Error(scene.GetError());
		Result<const Json*> validation = ReadObject(json, "validation", "validation");
		if (validation.IsError())
			return Error(validation.GetError());
		Result<const Json*> quit = ReadObject(json, "quit", "quit");
		if (quit.IsError())
			return Error(quit.GetError());

		const Result<void> reads[] = {
			ReadString(json, "game", "game", report.Game),
			ReadString(**scene, "reference", "startScene.reference", report.StartScene),
			ReadBool(**scene, "loaded", "startScene.loaded", report.StartSceneLoaded),
			ReadString(**scene, "name", "startScene.name", report.StartSceneName),
			ReadCount(json, "frames", "frames", report.Frames),
			ReadCount(json, "requestedFrames", "requestedFrames", report.RequestedFrames),
			ReadCount(json, "scriptFaults", "scriptFaults", report.ScriptFaults),
			ReadCount(json, "engineErrors", "engineErrors", report.EngineErrors),
			ReadCount(json, "runtimeFailures", "runtimeFailures", report.RuntimeFailures),
			ReadBool(**validation, "enabled", "validation.enabled", report.ValidationEnabled),
			ReadCount(**validation, "messages", "validation.messages", report.ValidationMessages),
			ReadBool(**quit, "requested", "quit.requested", report.QuitRequested),
			ReadInt32(**quit, "exitCode", "quit.exitCode", report.QuitExitCode),
			ReadInt32(json, "exitCode", "exitCode", report.ExitCode),
		};
		for (const Result<void>& read : reads)
		{
			if (read.IsError())
				return Error(read.GetError());
		}
		return report;
	}

}
