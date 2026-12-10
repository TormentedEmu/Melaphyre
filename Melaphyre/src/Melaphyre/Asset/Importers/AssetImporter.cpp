#include "mppch.h"
#include "AssetImporter.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Importers/AnimatorControllerImporter.h"
#include "Melaphyre/Asset/Importers/EnvironmentMapImporter.h"
#include "Melaphyre/Asset/Importers/FbxImporter.h"
#include "Melaphyre/Asset/Importers/FontImporter.h"
#include "Melaphyre/Asset/Importers/GltfImporter.h"
#include "Melaphyre/Asset/Importers/LuaScriptImporter.h"
#include "Melaphyre/Asset/Importers/MaterialImporter.h"
#include "Melaphyre/Asset/Importers/PluginAssemblyImporter.h"
#include "Melaphyre/Asset/Importers/PrefabImporter.h"
#include "Melaphyre/Asset/Importers/SceneImporter.h"
#include "Melaphyre/Asset/Importers/TextureImporter.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

namespace Melaphyre {

	namespace {

		struct ImporterRegistryData
		{
			std::vector<Scope<AssetImporter>> Importers; // registration order
			std::unordered_map<std::string, const AssetImporter*> ByExtension;
		};

		ImporterRegistryData& GetData()
		{
			static ImporterRegistryData s_Data;
			return s_Data;
		}

		void RebuildExtensionIndex(ImporterRegistryData& data)
		{
			data.ByExtension.clear();
			for (const Scope<AssetImporter>& importer : data.Importers)
			{
				for (const std::string& extension : importer->GetExtensions())
					data.ByExtension[extension] = importer.get();
			}
		}

	}

	void ImportCache::Store(std::string key, std::shared_ptr<void> value)
	{
		std::erase_if(m_Entries, [&](const auto& entry) { return entry.first == key; });
		if (m_Entries.size() >= MaxEntries)
			m_Entries.erase(m_Entries.begin());
		m_Entries.emplace_back(std::move(key), std::move(value));
	}

	bool ImportContext::HasErrors() const
	{
		return std::any_of(Messages.begin(), Messages.end(), [](const ImportMessage& message) { return message.Severity == ImportMessageSeverity::Error; });
	}

	AssetHandle ImportContext::AllocateHandle()
	{
		if (!Handles)
			return 0;
		while (true)
		{
			const AssetHandle handle = Handles->GeneratePersistent();
			const bool usedHere = handle == Handle || std::any_of(SubAssets.begin(), SubAssets.end(), [&](const SubAssetEntry& entry) { return entry.Handle == handle; });
			if (!usedHere && (!IsHandleUsed || !IsHandleUsed(handle)))
				return handle;
		}
	}

	bool ImportContext::IsPathAllowed(const std::filesystem::path& path) const
	{
		if (ProjectDirectory.empty())
			return true;
		return AssetPath::MakeRelative(ProjectDirectory, path.lexically_normal()).has_value();
	}

	Result<ScopedBuffer> ImportContext::ReadFile(const std::filesystem::path& path)
	{
		const std::filesystem::path normal = path.lexically_normal();
		if (!IsPathAllowed(normal))
			return Error("'{}' is outside the project", FileSystem::ToUTF8(normal));
		std::vector<ImportFileRecord> records;
		Result<ScopedBuffer> bytes = ReadRecorded(normal, records);
		// A missing file is recorded too: when it appears, the import is stale and its dependents re-import.
		for (const ImportFileRecord& record : records)
			RecordFile(record);
		if (bytes.IsError())
			return Error(bytes.GetError());
		return bytes;
	}

	void ImportContext::RecordMissing(const std::filesystem::path& path)
	{
		// Only paths an artifact can name (relative project paths without backslashes or colons,
		// Docs/Design/AssetPipeline.md §2.3): one odd probe must not make the whole import uncacheable.
		if (!IsPathAllowed(path))
			return;
		const std::filesystem::path normal = path.lexically_normal();
		const std::optional<std::string> relative = AssetPath::MakeRelative(ProjectDirectory, normal);
		if (relative && PackageArchive::IsValidEntryPath(*relative))
			RecordFile({ normal, 0, 0, true });
	}

	void ImportContext::RecordFile(const ImportFileRecord& record)
	{
		const auto known = std::find_if(FilesRead.begin(), FilesRead.end(), [&](const ImportFileRecord& file) { return file.Path == record.Path; });
		if (known == FilesRead.end())
			FilesRead.push_back(record);
		else if (known->Missing != record.Missing || known->Size != record.Size || known->Hash != record.Hash)
			InconsistentReads = true; // read twice with different contents: the result is not cached
		if (record.Path != SourcePath.lexically_normal() && std::find(Dependencies.begin(), Dependencies.end(), record.Path) == Dependencies.end())
			Dependencies.push_back(record.Path);
	}

	Result<ScopedBuffer> ImportContext::ReadRecorded(const std::filesystem::path& path, std::vector<ImportFileRecord>& records)
	{
		Result<ScopedBuffer> bytes = VirtualFileSystem::ReadBinary(path);
		if (bytes.IsError())
		{
			if (!VirtualFileSystem::Exists(path))
				records.push_back({ path.lexically_normal(), 0, 0, true });
			return Error(bytes.GetError());
		}
		ImportFileRecord record;
		record.Path = path.lexically_normal();
		record.Size = bytes->Size();
		record.Hash = Hash::XXH3(bytes->GetSpan());
		records.push_back(std::move(record));
		return bytes;
	}

	const ImportSettingsSchema& AssetImporter::GetSettingsSchema() const
	{
		static const ImportSettingsSchema s_Empty;
		return s_Empty;
	}

	void AssetImporter::ApplyDefaults(ImportSettings&, const ImportDefaults&) const
	{
	}

	Result<void> AssetImporter::UpdateSubAssets(ImportContext& context) const
	{
		context.SubAssets.clear();
		return {};
	}

	Result<Ref<Asset>> AssetImporter::RunImport(ImportContext& context) const
	{
		try
		{
			return Import(context);
		}
		catch (const std::bad_alloc&)
		{
			return Error("out of memory (the {} importer)", GetName());
		}
		catch (const std::exception& exception)
		{
			return Error("the {} importer failed: {}", GetName(), exception.what());
		}
	}

	Result<void> AssetImporter::RunUpdateSubAssets(ImportContext& context) const
	{
		try
		{
			return UpdateSubAssets(context);
		}
		catch (const std::bad_alloc&)
		{
			return Error("out of memory (the {} importer)", GetName());
		}
		catch (const std::exception& exception)
		{
			return Error("the {} importer failed: {}", GetName(), exception.what());
		}
	}

	void AssetImporterRegistry::Register(Scope<AssetImporter> importer)
	{
		MP_CORE_ASSERT(importer, "Registering a null importer");
		ImporterRegistryData& data = GetData();
		const std::string name(importer->GetName());
		std::erase_if(data.Importers, [&](const Scope<AssetImporter>& existing) { return existing->GetName() == name; });

		for (const std::string& extension : importer->GetExtensions())
		{
			MP_CORE_ASSERT(extension == AssetPath::GetExtension("x" + extension), "Importer extensions are lower-case and start with a dot");
			if (const auto it = data.ByExtension.find(extension); it != data.ByExtension.end() && it->second->GetName() != name)
				MP_CORE_WARN("The {} importer takes over '{}' files from the {} importer", name, extension, it->second->GetName());
		}
		data.Importers.push_back(std::move(importer));
		RebuildExtensionIndex(data);
	}

	bool AssetImporterRegistry::Unregister(std::string_view name)
	{
		ImporterRegistryData& data = GetData();
		const size_t removed = std::erase_if(data.Importers, [&](const Scope<AssetImporter>& importer) { return importer->GetName() == name; });
		RebuildExtensionIndex(data);
		return removed > 0;
	}

	void AssetImporterRegistry::RegisterBuiltinImporters()
	{
		Register(CreateScope<TextureImporter>());
		Register(CreateScope<EnvironmentMapImporter>());
		Register(CreateScope<GltfImporter>());
		Register(CreateScope<FbxImporter>());
		Register(CreateScope<MaterialImporter>());
		Register(CreateScope<FontImporter>());
		Register(CreateScope<LuaScriptImporter>());
		Register(CreateScope<SceneImporter>());
		Register(CreateScope<PrefabImporter>());
		Register(CreateScope<PluginAssemblyImporter>());
		Register(CreateScope<AnimatorControllerImporter>());
	}

	void AssetImporterRegistry::Clear()
	{
		ImporterRegistryData& data = GetData();
		data.Importers.clear();
		data.ByExtension.clear();
	}

	const AssetImporter* AssetImporterRegistry::FindByName(std::string_view name)
	{
		for (const Scope<AssetImporter>& importer : GetData().Importers)
		{
			if (importer->GetName() == name)
				return importer.get();
		}
		return nullptr;
	}

	const AssetImporter* AssetImporterRegistry::FindByExtension(std::string_view extension)
	{
		const ImporterRegistryData& data = GetData();
		const auto it = data.ByExtension.find(std::string(extension));
		return it != data.ByExtension.end() ? it->second : nullptr;
	}

	const AssetImporter* AssetImporterRegistry::FindByType(AssetType type)
	{
		for (const Scope<AssetImporter>& importer : GetData().Importers)
		{
			if (importer->GetAssetType() == type)
				return importer.get();
		}
		return nullptr;
	}

	const AssetImporter* AssetImporterRegistry::FindForFile(std::string_view path, AssetType type)
	{
		const AssetImporter* importer = FindByExtension(AssetPath::GetExtension(path));
		if (importer && (type == AssetType::None || importer->GetAssetType() == type))
			return importer;
		return type == AssetType::None ? nullptr : FindByType(type);
	}

	std::vector<const AssetImporter*> AssetImporterRegistry::GetAll()
	{
		std::vector<const AssetImporter*> importers;
		for (const Scope<AssetImporter>& importer : GetData().Importers)
			importers.push_back(importer.get());
		return importers;
	}

}
