#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Asset/ImportSettings.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	enum class AssetState : uint8_t
	{
		Unloaded = 0, // known, not imported yet
		Loaded,
		Missing, // the source file is gone (references show as missing until the next scan)
		Failed,  // the last import failed; the error was logged
		Importing // a first import runs on an import worker (RequestAsset); a placeholder is used until then
	};

	std::string_view AssetStateToString(AssetState state);

	// An asset produced by importing part of a source file (a glTF mesh, material or texture). Keys
	// are stable ("Mesh0", "Material1", "Texture2", "Texture2@sRGB"); handles are stored in the
	// source's .meta so references survive re-imports.
	struct SubAssetEntry
	{
		std::string Key;
		std::string Name;
		AssetType Type = AssetType::None;
		AssetHandle Handle = 0;

		bool operator==(const SubAssetEntry&) const = default;
	};

	// Everything the asset database knows about one source file: what its .meta file stores plus its
	// project-relative path. The registry of an exported game (AssetRegistry.yaml) is a list of these.
	struct AssetRecord
	{
		AssetHandle Handle = 0;
		AssetType Type = AssetType::None;
		std::string Path; // project-relative, '/' separators ("Assets/Textures/a.png")
		std::string ImporterName;
		uint32_t ImporterVersion = 0;
		ImportSettings Settings;
		std::vector<SubAssetEntry> SubAssets; // sorted by Key (ordinal)

		const SubAssetEntry* FindSubAsset(std::string_view key) const;
		const SubAssetEntry* FindSubAsset(AssetHandle handle) const;
		void SortSubAssets();

		bool operator==(const AssetRecord&) const = default;
	};

	// The description of one asset (main or sub-asset) as the managers report it.
	struct AssetMetadata
	{
		AssetHandle Handle = 0;
		AssetType Type = AssetType::None;
		std::string Path;        // the source file (for sub-assets: the file they come from)
		std::string SubAssetKey; // "" for main assets
		std::string Name;        // the file stem for main assets, the sub-asset name otherwise
		AssetHandle Parent = 0;  // the main asset of a sub-asset

		bool IsSubAsset() const { return !SubAssetKey.empty(); }
	};

}
