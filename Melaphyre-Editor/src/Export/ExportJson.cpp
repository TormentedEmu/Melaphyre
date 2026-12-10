#include "Export/ExportJson.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Engine/VerificationReport.h"

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr uint32_t DefaultVerifyFrames = 120;
		constexpr size_t MaxLargestAssets = 20;

		// Absolute paths go out native but with '/' (RemoteControl.md §3.1).
		std::string PathText(const std::filesystem::path& path)
		{
			std::string text = FileSystem::ToUTF8(path);
			std::replace(text.begin(), text.end(), '\\', '/');
			return text;
		}

		Json LogLines(const std::vector<std::string>& lines)
		{
			Json log = Json::array();
			for (const std::string& line : lines)
				log.push_back(line);
			return log;
		}

		// The largest files and the totals of each kind of asset.
		Json AssetsJson(const std::vector<ExportedAsset>& assets)
		{
			const auto typeName = [](AssetType type) { return type == AssetType::None ? std::string("Other") : std::string(AssetTypeToString(type)); };
			struct Total
			{
				std::string Type;
				uint64_t Files = 0;
				uint64_t Bytes = 0;
			};
			std::vector<Total> totals;
			Json largest = Json::array();
			for (const ExportedAsset& asset : assets)
			{
				const std::string type = typeName(asset.Type);
				if (largest.size() < MaxLargestAssets)
					largest.push_back(Json{ { "path", asset.Path }, { "type", type }, { "bytes", asset.Bytes } });
				auto total = std::find_if(totals.begin(), totals.end(), [&](const Total& candidate) { return candidate.Type == type; });
				if (total == totals.end())
					total = totals.insert(totals.end(), Total{ type, 0, 0 });
				total->Files++;
				total->Bytes += asset.Bytes;
			}
			std::stable_sort(totals.begin(), totals.end(), [](const Total& a, const Total& b) { return a.Bytes > b.Bytes; });
			Json byType = Json::array();
			for (const Total& total : totals)
				byType.push_back(Json{ { "type", total.Type }, { "files", total.Files }, { "bytes", total.Bytes } });
			return Json{ { "largest", std::move(largest) }, { "byType", std::move(byType) } };
		}

		Json VerificationJson(const ExportVerification& verification)
		{
			Json json = Json::object();
			json["passed"] = verification.Passed;
			json["exitCode"] = verification.Run.ExitCode;
			json["frames"] = verification.Frames;
			json["framesRun"] = verification.Report ? Json(verification.Report->Frames) : Json(nullptr);
			json["timedOut"] = verification.Run.TimedOut;
			json["problems"] = LogLines(verification.Problems);
			json["report"] = verification.Report ? VerificationReportToJson(*verification.Report) : Json(nullptr);
			json["log"] = verification.Run.Log ? LogLines(*verification.Run.Log) : Json::array();
			json["output"] = LogLines(verification.Run.Output);
			return json;
		}

	}

	Schema ExportJson::ParameterSchema()
	{
		return Schema::Object()
			.Required("outputDir", Schema::String().MinLength(1).MaxLength(4096).Description("Absolute folder for the game, outside the project: missing, empty, or an earlier export (it holds .melaphyre-export)."))
			.Property("configuration", Schema::Enum({ "Dist", "Release" }).Default("Dist").Description("The engine build to ship: Dist (optimized, logs to file only) or Release."))
			.Property("clean", Schema::Boolean().Default(false).Description("Empty an earlier export's folder first (never a folder without .melaphyre-export)."))
			.Property("bundleDotNet", Schema::Boolean().Default(false).Description("Ship the .NET runtime with a game that has C# plugins (about 80 MB), so players need not install it."))
			.Property("verify", Schema::Boolean().Default(true).Description("Run the exported game headless afterwards."))
			.Property("verifyFrames", Schema::Integer().Range(1, GameExporter::MaxVerifyFrames).Default(DefaultVerifyFrames).Description("Frames of the verification run."));
	}

	Result<ExportOptions> ExportJson::ParseOptions(const Json& params)
	{
		if (!params.is_object())
			return Error("the parameters must be an object");

		ExportOptions options;
		const std::optional<std::string> outputDir = JsonUtils::GetString(params, "outputDir");
		if (!outputDir || outputDir->empty())
			return Error("outputDir must be a non-empty string");
		options.OutputDirectory = FileSystem::FromUTF8(*outputDir);
		if (!options.OutputDirectory.has_root_path())
			return Error("outputDir must be an absolute path (got '{}')", *outputDir);

		if (const Json* configuration = JsonUtils::Find(params, "configuration"))
		{
			const std::optional<ExportConfiguration> parsed = configuration->is_string() ? ExportConfigurationFromString(configuration->get<std::string>()) : std::nullopt;
			if (!parsed || *parsed == ExportConfiguration::Debug)
				return Error("configuration must be \"Dist\" or \"Release\"");
			options.Configuration = *parsed;
		}
		if (const Json* clean = JsonUtils::Find(params, "clean"))
		{
			if (!clean->is_boolean())
				return Error("clean must be a boolean");
			options.Clean = clean->get<bool>();
		}
		if (const Json* bundle = JsonUtils::Find(params, "bundleDotNet"))
		{
			if (!bundle->is_boolean())
				return Error("bundleDotNet must be a boolean");
			options.BundleDotNet = bundle->get<bool>();
		}
		if (const Json* verify = JsonUtils::Find(params, "verify"))
		{
			if (!verify->is_boolean())
				return Error("verify must be a boolean");
			options.Verify = verify->get<bool>();
		}
		options.VerifyFrames = DefaultVerifyFrames;
		if (JsonUtils::Find(params, "verifyFrames"))
		{
			const std::optional<int64_t> frames = JsonUtils::GetInteger(params, "verifyFrames");
			if (!frames || *frames < 1 || *frames > GameExporter::MaxVerifyFrames)
				return Error("verifyFrames must be an integer between 1 and {}", GameExporter::MaxVerifyFrames);
			options.VerifyFrames = static_cast<uint32_t>(*frames);
		}
		return options;
	}

	Json ExportJson::Report(const ExportReport& report)
	{
		Json plugins = Json::array();
		for (const std::string& plugin : report.Plugins)
			plugins.push_back(plugin);

		Json result = Json::object();
		result["executable"] = PathText(report.Executable);
		result["outputDir"] = PathText(report.OutputDirectory);
		result["sizeBytes"] = report.SizeBytes;
		result["durationSeconds"] = report.DurationSeconds;
		result["configuration"] = std::string(ExportConfigurationToString(report.Configuration));
		result["identity"] = report.Identity;
		result["fileCount"] = report.FileCount;
		result["archiveBytes"] = report.ArchiveBytes;
		result["assets"] = AssetsJson(report.Assets);
		result["plugins"] = std::move(plugins);
		result["dotNet"] = report.DotNetVersion.empty() ? Json(nullptr) : Json(report.DotNetVersion);
		result["verification"] = report.Verification ? VerificationJson(*report.Verification) : Json(nullptr);
		return result;
	}

	Json ExportJson::FailureData(const ExportFailure& failure, std::string_view message)
	{
		Json data = Json::object();
		data["step"] = failure.Step;
		data["detail"] = std::string(message);
		if (!failure.Path.empty())
			data["path"] = PathText(failure.Path);
		if (!failure.Log.empty())
			data["log"] = failure.Log;
		return data;
	}

	Json ExportJson::VerificationData(const ExportVerification& verification)
	{
		return VerificationJson(verification);
	}

}
