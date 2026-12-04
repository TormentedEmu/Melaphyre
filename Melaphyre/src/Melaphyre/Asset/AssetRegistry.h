#pragma once

#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Core/Result.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	// The in-memory index of every known source file and its sub-assets: by handle (main or sub),
	// by exact path and by case-folded path. Also the AssetRegistry.yaml format that exported games
	// read instead of .meta files:
	//
	//   FileVersion: 1
	//   Assets:
	//     - Handle: 7345981230984512
	//       Type: Texture2D
	//       Path: Assets/Textures/wood_albedo.png
	//       Importer: { Name: Texture, Version: 1 }
	//       Settings: { Usage: Color, ... }
	//       SubAssets: []
	//
	// Entries are sorted by path, sub-assets by key.
	class AssetRegistry
	{
	public:
		static constexpr int CurrentFileVersion = 1;

		// Adds a record or replaces the record with the same main handle. Fails, leaving the registry
		// unchanged, when the path or any of its handles belongs to another record, or a handle is
		// not a persistent handle.
		Result<void> Add(AssetRecord record);
		bool Remove(AssetHandle mainHandle);
		void Clear();

		const AssetRecord* FindRecord(AssetHandle mainHandle) const;
		// The record that owns `handle` (main or sub-asset).
		const AssetRecord* FindOwner(AssetHandle handle) const;
		const AssetRecord* FindByExactPath(std::string_view path) const;
		// Exact path, else a unique ASCII-case-insensitive match (with `caseMismatch` set). Several
		// case-insensitive matches are an error that lists them; no match returns nullptr.
		Result<const AssetRecord*> FindByPath(std::string_view path, bool* caseMismatch = nullptr) const;

		bool Contains(AssetHandle handle) const { return FindOwner(handle) != nullptr; }
		std::optional<AssetMetadata> GetMetadata(AssetHandle handle) const;

		size_t GetRecordCount() const { return m_Records.size(); }
		// Every record, sorted by path.
		std::vector<const AssetRecord*> GetRecords() const;

		std::string Serialize() const;
		static Result<AssetRegistry> Deserialize(std::string_view yaml, std::vector<std::string>* warnings = nullptr);
		Result<void> SaveToFile(const std::filesystem::path& path) const;
		static Result<AssetRegistry> LoadFromFile(const std::filesystem::path& path, std::vector<std::string>* warnings = nullptr);
	private:
		std::unordered_map<AssetHandle, AssetRecord> m_Records;   // by main handle
		std::unordered_map<AssetHandle, AssetHandle> m_Owners;    // every handle -> main handle
		std::unordered_map<std::string, AssetHandle> m_PathIndex; // exact path -> main handle
		std::unordered_map<std::string, std::vector<AssetHandle>> m_FoldedPathIndex;
	};

}
