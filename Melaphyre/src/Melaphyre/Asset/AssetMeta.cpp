#include "mppch.h"
#include "AssetMeta.h"

#include <yaml-cpp/yaml.h>

#include <charconv>

namespace Melaphyre {

	namespace {

		void Warn(std::vector<std::string>* warnings, std::string message)
		{
			if (warnings)
				warnings->push_back(std::move(message));
		}

		std::string ScalarOr(const YAML::Node& node, std::string_view fallback)
		{
			return node && node.IsScalar() ? node.Scalar() : std::string(fallback);
		}

		constexpr std::string_view s_KnownKeys[] = { "FileVersion", "Handle", "Type", "Importer", "Settings", "SubAssets" };

	}

	std::string AssetMetaSerializer::Serialize(const AssetRecord& record)
	{
		AssetRecord sorted = record;
		sorted.SortSubAssets();

		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "Handle" << YAML::Value << static_cast<uint64_t>(sorted.Handle);
		out << YAML::Key << "Type" << YAML::Value << std::string(AssetTypeToString(sorted.Type));
		out << YAML::Key << "Importer" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Name" << YAML::Value << sorted.ImporterName;
		out << YAML::Key << "Version" << YAML::Value << sorted.ImporterVersion;
		out << YAML::EndMap;
		out << YAML::Key << "Settings" << YAML::Value;
		ImportSettingsSerializer::Write(out, sorted.Settings, false);
		out << YAML::Key << "SubAssets" << YAML::Value;
		WriteSubAssets(out, sorted.SubAssets);
		out << YAML::EndMap;

		std::string text = out.c_str();
		text.push_back('\n');
		return text;
	}

	Result<AssetRecord> AssetMetaSerializer::Deserialize(std::string_view yaml, const MetaReadOptions& options)
	{
		if (options.NewerVersion)
			*options.NewerVersion = false;

		YAML::Node root;
		try
		{
			root = YAML::Load(std::string(yaml));
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid YAML at line {}, column {}: {}", exception.mark.line + 1, exception.mark.column + 1, exception.msg);
		}

		try
		{
			if (!root.IsMap())
				return Error("not a .meta file (expected a map)");

			const YAML::Node version = root["FileVersion"];
			int fileVersion = 0;
			if (!version || !YAML::convert<int>::decode(version, fileVersion) || fileVersion < 1)
				return Error("missing or invalid FileVersion");
			if (fileVersion > CurrentFileVersion)
			{
				if (options.NewerVersion)
					*options.NewerVersion = true;
				return Error("the .meta file was written by a newer Melaphyre (FileVersion {}, this engine reads up to {})", fileVersion, CurrentFileVersion);
			}

			for (const auto& entry : root)
			{
				const std::string key = ScalarOr(entry.first, "");
				if (std::find(std::begin(s_KnownKeys), std::end(s_KnownKeys), key) == std::end(s_KnownKeys))
					Warn(options.Warnings, fmt::format("unknown key '{}' was ignored", key));
			}

			AssetRecord record;
			record.Handle = ReadHandle(root["Handle"]);
			if (!IsPersistentAssetHandle(record.Handle))
			{
				Warn(options.Warnings, fmt::format("'{}' is not a valid asset handle", ScalarOr(root["Handle"], "")));
				record.Handle = 0;
			}

			const std::string typeName = ScalarOr(root["Type"], "");
			if (std::optional<AssetType> type = AssetTypeFromString(typeName); type && *type != AssetType::None)
				record.Type = *type;
			else
				Warn(options.Warnings, fmt::format("'{}' is not an asset type", typeName));

			const YAML::Node importer = root["Importer"];
			if (importer && importer.IsMap())
			{
				record.ImporterName = ScalarOr(importer["Name"], "");
				uint32_t importerVersion = 0;
				if (importer["Version"] && YAML::convert<uint32_t>::decode(importer["Version"], importerVersion))
					record.ImporterVersion = importerVersion;
			}

			Result<ImportSettings> settings = ImportSettingsSerializer::Read(root["Settings"]);
			if (settings.IsOk())
				record.Settings = std::move(*settings);
			else
				Warn(options.Warnings, fmt::format("{}; the default settings were used", settings.GetError()));

			record.SubAssets = ReadSubAssets(root["SubAssets"], options.Warnings);
			return record;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid .meta data: {}", exception.what());
		}
	}

	void AssetMetaSerializer::WriteSubAssets(YAML::Emitter& out, const std::vector<SubAssetEntry>& subAssets)
	{
		out << YAML::BeginSeq;
		for (const SubAssetEntry& entry : subAssets)
		{
			out << YAML::Flow << YAML::BeginMap;
			out << YAML::Key << "Key" << YAML::Value << entry.Key;
			out << YAML::Key << "Name" << YAML::Value << YAML::DoubleQuoted << entry.Name;
			out << YAML::Key << "Type" << YAML::Value << std::string(AssetTypeToString(entry.Type));
			out << YAML::Key << "Handle" << YAML::Value << static_cast<uint64_t>(entry.Handle);
			out << YAML::EndMap;
		}
		out << YAML::EndSeq;
	}

	std::vector<SubAssetEntry> AssetMetaSerializer::ReadSubAssets(const YAML::Node& node, std::vector<std::string>* warnings)
	{
		std::vector<SubAssetEntry> entries;
		if (!node || node.IsNull())
			return entries;
		if (!node.IsSequence())
		{
			Warn(warnings, "'SubAssets' is not a list; it was ignored");
			return entries;
		}

		for (const YAML::Node& element : node)
		{
			SubAssetEntry entry;
			if (element.IsMap())
			{
				entry.Key = ScalarOr(element["Key"], "");
				entry.Name = ScalarOr(element["Name"], "");
				entry.Type = AssetTypeFromString(ScalarOr(element["Type"], "")).value_or(AssetType::None);
				entry.Handle = ReadHandle(element["Handle"]);
			}

			const bool duplicate = std::any_of(entries.begin(), entries.end(), [&](const SubAssetEntry& other) { return other.Key == entry.Key; });
			if (entry.Key.empty() || entry.Type == AssetType::None || !IsPersistentAssetHandle(entry.Handle) || duplicate)
			{
				Warn(warnings, fmt::format("sub-asset entry '{}' is invalid; it was dropped", entry.Key));
				continue;
			}
			entries.push_back(std::move(entry));
		}
		std::sort(entries.begin(), entries.end(), [](const SubAssetEntry& left, const SubAssetEntry& right) { return left.Key < right.Key; });
		return entries;
	}

	AssetHandle AssetMetaSerializer::ReadHandle(const YAML::Node& node)
	{
		if (!node || !node.IsScalar())
			return 0;
		const std::string& text = node.Scalar();
		uint64_t value = 0;
		const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
		if (error != std::errc() || end != text.data() + text.size())
			return 0;
		return value;
	}

}
