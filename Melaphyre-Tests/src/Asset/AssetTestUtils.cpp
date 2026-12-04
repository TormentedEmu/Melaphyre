#include "AssetTestUtils.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"

#include <doctest/doctest.h>

namespace Melaphyre::Tests {

	std::filesystem::path GetTestAssetsDirectory()
	{
		return FileSystem::FromUTF8(MP_TESTS_ASSETS_DIR);
	}

	std::filesystem::path GetSyntheticImage(std::string_view name)
	{
		return GetTestAssetsDirectory() / "Synthetic" / "Images" / FileSystem::FromUTF8(name);
	}

	std::filesystem::path GetSyntheticGltf(std::string_view name)
	{
		return GetTestAssetsDirectory() / "Synthetic" / "glTF" / FileSystem::FromUTF8(name);
	}

	std::filesystem::path GetKhronosModel(std::string_view relativePath)
	{
		return GetTestAssetsDirectory() / "glTF" / FileSystem::FromUTF8(relativePath);
	}

	std::filesystem::path GetEngineResource(std::string_view relativePath)
	{
		Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory();
		REQUIRE(resources.IsOk());
		return *resources / FileSystem::FromUTF8(relativePath);
	}

	LogCapture::LogCapture()
		: m_Start(Log::GetBuffer() ? Log::GetBuffer()->GetLatestSequence() : 0)
	{
	}

	std::vector<LogEntry> LogCapture::GetEntries(LogLevel minimumLevel) const
	{
		std::vector<LogEntry> entries;
		if (!Log::GetBuffer())
			return entries;
		for (LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(m_Start))
		{
			if (entry.Level >= minimumLevel)
				entries.push_back(std::move(entry));
		}
		return entries;
	}

	bool LogCapture::Contains(std::string_view text, LogLevel minimumLevel) const
	{
		for (const LogEntry& entry : GetEntries(minimumLevel))
		{
			if (entry.Message.find(text) != std::string::npos)
				return true;
		}
		return false;
	}

	size_t LogCapture::Count(LogLevel minimumLevel) const
	{
		return GetEntries(minimumLevel).size();
	}

	std::string LogCapture::Describe(LogLevel minimumLevel) const
	{
		std::string text;
		for (const LogEntry& entry : GetEntries(minimumLevel))
			text += entry.Message + '\n';
		return text;
	}

	TestProject::TestProject()
		: m_Directory("MelaphyreAssetTest")
	{
		std::filesystem::create_directories(m_Directory.GetPath() / "Assets");
		std::filesystem::create_directories(m_Directory.GetPath() / "Library");
	}

	std::filesystem::path TestProject::GetPath(std::string_view relativePath) const
	{
		return AssetPath::ToAbsolute(m_Directory.GetPath(), relativePath);
	}

	void TestProject::WriteText(std::string_view relativePath, std::string_view text) const
	{
		const std::filesystem::path path = GetPath(relativePath);
		std::filesystem::create_directories(path.parent_path());
		REQUIRE(FileSystem::WriteText(path, text).IsOk());
	}

	void TestProject::Copy(const std::filesystem::path& source, std::string_view relativePath) const
	{
		const std::filesystem::path path = GetPath(relativePath);
		std::filesystem::create_directories(path.parent_path());
		std::filesystem::copy_file(source, path, std::filesystem::copy_options::overwrite_existing);
	}

	std::string TestProject::ReadText(std::string_view relativePath) const
	{
		Result<std::string> text = FileSystem::ReadText(GetPath(relativePath));
		return text ? *text : std::string();
	}

	bool TestProject::Exists(std::string_view relativePath) const
	{
		return std::filesystem::exists(GetPath(relativePath));
	}

	void TestProject::Remove(std::string_view relativePath) const
	{
		std::filesystem::remove(GetPath(relativePath));
	}

	void TestProject::Rename(std::string_view from, std::string_view to) const
	{
		std::filesystem::create_directories(GetPath(to).parent_path());
		std::filesystem::rename(GetPath(from), GetPath(to));
	}

	Ref<EditorAssetManager> TestProject::CreateManager(uint64_t seed) const
	{
		EditorAssetManagerSpecification specification;
		specification.ProjectDirectory = m_Directory.GetPath();
		specification.HandleSeed = seed;
		specification.WatchFiles = false;
		return CreateRef<EditorAssetManager>(specification);
	}

	DirectImport::DirectImport(std::filesystem::path file, std::filesystem::path projectDirectory)
		: m_File(std::move(file)), m_ProjectDirectory(projectDirectory.empty() ? m_File.parent_path() : std::move(projectDirectory))
	{
		m_Importer = AssetImporterRegistry::FindByExtension(AssetPath::GetExtension(FileSystem::ToUTF8(m_File.filename())));
		REQUIRE(m_Importer != nullptr);
		m_Settings = ImportSettings::FromSchema(m_Importer->GetSettingsSchema());
	}

	ImportContext DirectImport::MakeContext(std::string_view subAssetKey)
	{
		ImportContext context;
		context.SourcePath = m_File;
		context.AssetPath = FileSystem::ToUTF8(m_File.filename());
		context.ProjectDirectory = m_ProjectDirectory;
		context.Handle = 5000;
		context.Settings = m_Settings;
		context.SubAssets = m_SubAssets;
		context.SubAssetKey = std::string(subAssetKey);
		context.Handles = &m_Handles;
		return context;
	}

	Result<void> DirectImport::UpdateSubAssets()
	{
		ImportContext context = MakeContext("");
		Result<void> result = m_Importer->UpdateSubAssets(context);
		m_Messages.insert(m_Messages.end(), context.Messages.begin(), context.Messages.end());
		m_Dependencies.insert(m_Dependencies.end(), context.Dependencies.begin(), context.Dependencies.end());
		if (result.IsOk())
			m_SubAssets = context.SubAssets;
		return result;
	}

	Result<Ref<Asset>> DirectImport::Import(std::string_view subAssetKey)
	{
		ImportContext context = MakeContext(subAssetKey);
		Result<Ref<Asset>> result = m_Importer->Import(context);
		m_Messages.insert(m_Messages.end(), context.Messages.begin(), context.Messages.end());
		m_Dependencies.insert(m_Dependencies.end(), context.Dependencies.begin(), context.Dependencies.end());
		return result;
	}

	AssetHandle DirectImport::GetHandle(std::string_view key) const
	{
		for (const SubAssetEntry& entry : m_SubAssets)
		{
			if (entry.Key == key)
				return entry.Handle;
		}
		return 0;
	}

	size_t DirectImport::CountMessages(ImportMessageSeverity severity) const
	{
		return static_cast<size_t>(std::count_if(m_Messages.begin(), m_Messages.end(), [&](const ImportMessage& message) { return message.Severity == severity; }));
	}

	bool DirectImport::HasMessage(ImportMessageSeverity severity, std::string_view text) const
	{
		return std::any_of(m_Messages.begin(), m_Messages.end(), [&](const ImportMessage& message) { return message.Severity == severity && message.Text.find(text) != std::string::npos; });
	}

}
