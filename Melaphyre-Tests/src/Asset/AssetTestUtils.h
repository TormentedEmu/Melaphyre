#pragma once

#include "TestUtils.h"

#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Core/LogBuffer.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre::Tests {

	// Melaphyre-Tests/Assets and its parts.
	std::filesystem::path GetTestAssetsDirectory();
	std::filesystem::path GetSyntheticImage(std::string_view name);
	std::filesystem::path GetSyntheticGltf(std::string_view name);
	std::filesystem::path GetKhronosModel(std::string_view relativePath);
	std::filesystem::path GetEngineResource(std::string_view relativePath);

	// Log messages of at least `level` written since construction.
	class LogCapture
	{
	public:
		LogCapture();
		std::vector<LogEntry> GetEntries(LogLevel minimumLevel = LogLevel::Warning) const;
		bool Contains(std::string_view text, LogLevel minimumLevel = LogLevel::Warning) const;
		size_t Count(LogLevel minimumLevel) const;
		// Every captured message of at least `minimumLevel`, one per line (for INFO()).
		std::string Describe(LogLevel minimumLevel = LogLevel::Warning) const;
	private:
		uint64_t m_Start = 0;
	};

	// A temporary project folder (Assets/, Library/) and an editor asset manager on it with a fixed
	// handle seed and no background watcher.
	class TestProject
	{
	public:
		TestProject();

		const std::filesystem::path& GetDirectory() const { return m_Directory.GetPath(); }
		std::filesystem::path GetPath(std::string_view relativePath) const;
		void WriteText(std::string_view relativePath, std::string_view text) const;
		void Copy(const std::filesystem::path& source, std::string_view relativePath) const;
		std::string ReadText(std::string_view relativePath) const;
		bool Exists(std::string_view relativePath) const;
		void Remove(std::string_view relativePath) const;
		void Rename(std::string_view from, std::string_view to) const;

		Ref<EditorAssetManager> CreateManager(uint64_t seed = 1234) const;
	private:
		TemporaryDirectory m_Directory;
	};

	// Runs an importer directly (no manager): settings start at the schema defaults, the sub-asset
	// table is built with a seeded handle generator, and messages accumulate.
	class DirectImport
	{
	public:
		explicit DirectImport(std::filesystem::path file, std::filesystem::path projectDirectory = {});

		ImportSettings& GetSettings() { return m_Settings; }
		Result<void> UpdateSubAssets();
		Result<Ref<Asset>> Import(std::string_view subAssetKey = "");

		template<typename T>
		Ref<T> ImportAs(std::string_view subAssetKey = "")
		{
			Result<Ref<Asset>> asset = Import(subAssetKey);
			if (asset.IsError() || !*asset || (*asset)->GetAssetType() != T::GetStaticType())
				return nullptr;
			return std::static_pointer_cast<T>(*asset);
		}

		const std::vector<SubAssetEntry>& GetSubAssets() const { return m_SubAssets; }
		AssetHandle GetHandle(std::string_view key) const;
		const std::vector<ImportMessage>& GetMessages() const { return m_Messages; }
		size_t CountMessages(ImportMessageSeverity severity) const;
		bool HasMessage(ImportMessageSeverity severity, std::string_view text) const;
		const std::vector<std::filesystem::path>& GetDependencies() const { return m_Dependencies; }
	private:
		ImportContext MakeContext(std::string_view subAssetKey);
	private:
		std::filesystem::path m_File;
		std::filesystem::path m_ProjectDirectory;
		const AssetImporter* m_Importer = nullptr;
		ImportSettings m_Settings;
		std::vector<SubAssetEntry> m_SubAssets;
		AssetHandleGenerator m_Handles = AssetHandleGenerator(42);
		std::vector<ImportMessage> m_Messages;
		std::vector<std::filesystem::path> m_Dependencies;
	};

}
