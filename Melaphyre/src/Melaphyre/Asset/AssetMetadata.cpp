#include "mppch.h"
#include "AssetMetadata.h"

namespace Melaphyre {

	std::string_view AssetStateToString(AssetState state)
	{
		switch (state)
		{
			case AssetState::Unloaded: return "Unloaded";
			case AssetState::Loaded: return "Loaded";
			case AssetState::Missing: return "Missing";
			case AssetState::Failed: return "Failed";
			case AssetState::Importing: return "Importing";
		}
		return "Unknown";
	}

	const SubAssetEntry* AssetRecord::FindSubAsset(std::string_view key) const
	{
		for (const SubAssetEntry& entry : SubAssets)
		{
			if (entry.Key == key)
				return &entry;
		}
		return nullptr;
	}

	const SubAssetEntry* AssetRecord::FindSubAsset(AssetHandle handle) const
	{
		for (const SubAssetEntry& entry : SubAssets)
		{
			if (entry.Handle == handle)
				return &entry;
		}
		return nullptr;
	}

	void AssetRecord::SortSubAssets()
	{
		std::sort(SubAssets.begin(), SubAssets.end(), [](const SubAssetEntry& left, const SubAssetEntry& right) { return left.Key < right.Key; });
	}

}
