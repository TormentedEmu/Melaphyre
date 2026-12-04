#pragma once

#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Core/Result.h"

#include <string>
#include <string_view>
#include <vector>

namespace YAML {

	class Emitter;
	class Node;

}

namespace Melaphyre {

	struct MetaReadOptions
	{
		std::vector<std::string>* Warnings = nullptr;
		// Set when the file was written by a newer engine (the caller must leave it untouched).
		bool* NewerVersion = nullptr;
	};

	// The .meta sidecar files (Docs/Design/Assets.md §5):
	//
	//   FileVersion: 1
	//   Handle: 7345981230984512
	//   Type: Texture2D
	//   Importer:
	//     Name: Texture
	//     Version: 1
	//   Settings:
	//     Usage: Color
	//   SubAssets: []
	//
	// Output is stable (keys in this order, sub-assets sorted by key, LF line endings), so writing an
	// unchanged record produces identical bytes. Reading never fails on unknown keys (warnings) and
	// repairs what it can: an invalid handle or type reads as 0 / None for the caller to replace;
	// malformed sub-asset entries are dropped.
	class AssetMetaSerializer
	{
	public:
		static constexpr int CurrentFileVersion = 1;

		static std::string Serialize(const AssetRecord& record);
		// The record without its Path (the caller knows which file the .meta belongs to).
		static Result<AssetRecord> Deserialize(std::string_view yaml, const MetaReadOptions& options = {});

		// Shared with AssetRegistry.yaml.
		static void WriteSubAssets(YAML::Emitter& out, const std::vector<SubAssetEntry>& subAssets);
		static std::vector<SubAssetEntry> ReadSubAssets(const YAML::Node& node, std::vector<std::string>* warnings);
		static AssetHandle ReadHandle(const YAML::Node& node);
	};

}
