#include "mppch.h"
#include "AssetRegistry.h"

#include "Melaphyre/Asset/AssetMeta.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include <yaml-cpp/yaml.h>

namespace Melaphyre {

	namespace {

		std::string FoldCase(std::string_view text)
		{
			std::string folded(text);
			for (char& character : folded)
				character = StringUtils::ToLowerASCII(character);
			return folded;
		}

		void Warn(std::vector<std::string>* warnings, std::string message)
		{
			if (warnings)
				warnings->push_back(std::move(message));
		}

	}

	Result<void> AssetRegistry::Add(AssetRecord record)
	{
		if (!IsPersistentAssetHandle(record.Handle))
			return Error("'{}': {} is not a project asset handle", record.Path, record.Handle);
		Result<std::string> path = AssetPath::Normalize(record.Path);
		if (path.IsError())
			return Error(path.GetError());
		record.Path = std::move(*path);

		const auto isForeign = [&](AssetHandle handle) {
			const auto it = m_Owners.find(handle);
			return it != m_Owners.end() && it->second != record.Handle;
		};

		if (isForeign(record.Handle))
			return Error("'{}': handle {} is already used by another asset", record.Path, record.Handle);
		if (const auto it = m_PathIndex.find(record.Path); it != m_PathIndex.end() && it->second != record.Handle)
			return Error("'{}' is already registered with handle {}", record.Path, it->second);

		std::unordered_set<AssetHandle> seen = { record.Handle };
		for (const SubAssetEntry& entry : record.SubAssets)
		{
			if (!IsPersistentAssetHandle(entry.Handle))
				return Error("'{}#{}': {} is not a project asset handle", record.Path, entry.Key, entry.Handle);
			if (!seen.insert(entry.Handle).second || isForeign(entry.Handle))
				return Error("'{}#{}': handle {} is already used by another asset", record.Path, entry.Key, entry.Handle);
		}

		Remove(record.Handle);
		record.SortSubAssets();
		const AssetHandle handle = record.Handle;
		m_Owners[handle] = handle;
		for (const SubAssetEntry& entry : record.SubAssets)
			m_Owners[entry.Handle] = handle;
		m_PathIndex[record.Path] = handle;
		m_FoldedPathIndex[FoldCase(record.Path)].push_back(handle);
		m_Records[handle] = std::move(record);
		return {};
	}

	bool AssetRegistry::Remove(AssetHandle mainHandle)
	{
		const auto it = m_Records.find(mainHandle);
		if (it == m_Records.end())
			return false;

		const AssetRecord& record = it->second;
		m_Owners.erase(record.Handle);
		for (const SubAssetEntry& entry : record.SubAssets)
			m_Owners.erase(entry.Handle);
		m_PathIndex.erase(record.Path);
		const std::string folded = FoldCase(record.Path);
		if (auto folds = m_FoldedPathIndex.find(folded); folds != m_FoldedPathIndex.end())
		{
			std::erase(folds->second, mainHandle);
			if (folds->second.empty())
				m_FoldedPathIndex.erase(folds);
		}
		m_Records.erase(it);
		return true;
	}

	void AssetRegistry::Clear()
	{
		m_Records.clear();
		m_Owners.clear();
		m_PathIndex.clear();
		m_FoldedPathIndex.clear();
	}

	const AssetRecord* AssetRegistry::FindRecord(AssetHandle mainHandle) const
	{
		const auto it = m_Records.find(mainHandle);
		return it != m_Records.end() ? &it->second : nullptr;
	}

	const AssetRecord* AssetRegistry::FindOwner(AssetHandle handle) const
	{
		const auto it = m_Owners.find(handle);
		return it != m_Owners.end() ? FindRecord(it->second) : nullptr;
	}

	const AssetRecord* AssetRegistry::FindByExactPath(std::string_view path) const
	{
		const auto it = m_PathIndex.find(std::string(path));
		return it != m_PathIndex.end() ? FindRecord(it->second) : nullptr;
	}

	Result<const AssetRecord*> AssetRegistry::FindByPath(std::string_view path, bool* caseMismatch) const
	{
		if (caseMismatch)
			*caseMismatch = false;
		if (const AssetRecord* record = FindByExactPath(path))
			return record;

		const auto it = m_FoldedPathIndex.find(FoldCase(path));
		if (it == m_FoldedPathIndex.end() || it->second.empty())
			return static_cast<const AssetRecord*>(nullptr);
		if (it->second.size() > 1)
		{
			std::vector<std::string> candidates;
			for (AssetHandle handle : it->second)
				candidates.push_back(FindRecord(handle)->Path);
			std::sort(candidates.begin(), candidates.end());
			return Error("'{}' matches several assets that differ only in case: {}", path, fmt::join(candidates, ", "));
		}
		if (caseMismatch)
			*caseMismatch = true;
		return FindRecord(it->second.front());
	}

	std::optional<AssetMetadata> AssetRegistry::GetMetadata(AssetHandle handle) const
	{
		const AssetRecord* record = FindOwner(handle);
		if (!record)
			return std::nullopt;

		AssetMetadata metadata;
		metadata.Handle = handle;
		metadata.Path = record->Path;
		if (record->Handle == handle)
		{
			metadata.Type = record->Type;
			metadata.Name = AssetPath::GetStem(record->Path);
			return metadata;
		}

		const SubAssetEntry* entry = record->FindSubAsset(handle);
		metadata.Type = entry->Type;
		metadata.SubAssetKey = entry->Key;
		metadata.Name = entry->Name;
		metadata.Parent = record->Handle;
		return metadata;
	}

	std::vector<const AssetRecord*> AssetRegistry::GetRecords() const
	{
		std::vector<const AssetRecord*> records;
		records.reserve(m_Records.size());
		for (const auto& [handle, record] : m_Records)
			records.push_back(&record);
		std::sort(records.begin(), records.end(), [](const AssetRecord* left, const AssetRecord* right) { return left->Path < right->Path; });
		return records;
	}

	std::string AssetRegistry::Serialize() const
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "Assets" << YAML::Value << YAML::BeginSeq;
		for (const AssetRecord* record : GetRecords())
		{
			out << YAML::BeginMap;
			out << YAML::Key << "Handle" << YAML::Value << static_cast<uint64_t>(record->Handle);
			out << YAML::Key << "Type" << YAML::Value << std::string(AssetTypeToString(record->Type));
			out << YAML::Key << "Path" << YAML::Value << YAML::DoubleQuoted << record->Path;
			out << YAML::Key << "Importer" << YAML::Value << YAML::Flow << YAML::BeginMap;
			out << YAML::Key << "Name" << YAML::Value << record->ImporterName;
			out << YAML::Key << "Version" << YAML::Value << record->ImporterVersion;
			out << YAML::EndMap;
			out << YAML::Key << "Settings" << YAML::Value;
			ImportSettingsSerializer::Write(out, record->Settings, true);
			out << YAML::Key << "SubAssets" << YAML::Value;
			AssetMetaSerializer::WriteSubAssets(out, record->SubAssets);
			out << YAML::EndMap;
		}
		out << YAML::EndSeq;
		out << YAML::EndMap;

		std::string text = out.c_str();
		text.push_back('\n');
		return text;
	}

	Result<AssetRegistry> AssetRegistry::Deserialize(std::string_view yaml, std::vector<std::string>* warnings)
	{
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
				return Error("not an asset registry (expected a map)");
			int fileVersion = 0;
			if (!root["FileVersion"] || !YAML::convert<int>::decode(root["FileVersion"], fileVersion) || fileVersion < 1)
				return Error("missing or invalid FileVersion");
			if (fileVersion > CurrentFileVersion)
				return Error("the asset registry was written by a newer Melaphyre (FileVersion {}, this engine reads up to {})", fileVersion, CurrentFileVersion);

			const YAML::Node assets = root["Assets"];
			if (assets && !assets.IsNull() && !assets.IsSequence())
				return Error("'Assets' must be a list");

			AssetRegistry registry;
			size_t index = 0;
			for (const YAML::Node& node : assets)
			{
				if (!node.IsMap())
					return Error("asset #{}: expected a map", index);

				AssetRecord record;
				record.Handle = AssetMetaSerializer::ReadHandle(node["Handle"]);
				record.Path = node["Path"] && node["Path"].IsScalar() ? node["Path"].Scalar() : std::string();
				const std::string typeName = node["Type"] && node["Type"].IsScalar() ? node["Type"].Scalar() : std::string();
				const std::optional<AssetType> type = AssetTypeFromString(typeName);
				if (!type || *type == AssetType::None)
					return Error("asset #{} ('{}'): '{}' is not an asset type", index, record.Path, typeName);
				record.Type = *type;

				if (const YAML::Node importer = node["Importer"]; importer && importer.IsMap())
				{
					record.ImporterName = importer["Name"] && importer["Name"].IsScalar() ? importer["Name"].Scalar() : std::string();
					uint32_t version = 0;
					if (importer["Version"] && YAML::convert<uint32_t>::decode(importer["Version"], version))
						record.ImporterVersion = version;
				}

				Result<ImportSettings> settings = ImportSettingsSerializer::Read(node["Settings"]);
				if (settings.IsError())
					return Error("asset #{} ('{}'): {}", index, record.Path, settings.GetError());
				record.Settings = std::move(*settings);

				std::vector<std::string> subAssetWarnings;
				record.SubAssets = AssetMetaSerializer::ReadSubAssets(node["SubAssets"], &subAssetWarnings);
				for (std::string& warning : subAssetWarnings)
					Warn(warnings, fmt::format("'{}': {}", record.Path, warning));

				if (Result<void> added = registry.Add(std::move(record)); added.IsError())
					return Error("asset #{}: {}", index, added.GetError());
				index++;
			}
			return registry;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid asset registry: {}", exception.what());
		}
	}

	Result<void> AssetRegistry::SaveToFile(const std::filesystem::path& path) const
	{
		return FileSystem::WriteTextAtomic(path, Serialize());
	}

	Result<AssetRegistry> AssetRegistry::LoadFromFile(const std::filesystem::path& path, std::vector<std::string>* warnings)
	{
		Result<std::string> text = VirtualFileSystem::ReadText(path);
		if (text.IsError())
			return Error(text.GetError());
		Result<AssetRegistry> registry = Deserialize(*text, warnings);
		if (registry.IsError())
			return Error("{}: {}", FileSystem::ToUTF8(path), registry.GetError());
		return registry;
	}

}
