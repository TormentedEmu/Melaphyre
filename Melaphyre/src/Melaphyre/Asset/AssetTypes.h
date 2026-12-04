#pragma once

#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace Melaphyre {

	// Assets are referenced by a stable 64-bit handle stored in the asset's .meta file
	// (Docs/Architecture.md §4.7). Handle 0 is "no asset"; handles below FirstUserAssetHandle are
	// reserved for built-in assets.
	using AssetHandle = UUID;

	inline constexpr uint64_t FirstUserAssetHandle = 1024;

	enum class AssetType : uint16_t
	{
		None = 0,
		Scene,
		Prefab,
		Model,
		StaticMesh,
		Material,
		Texture2D,
		EnvironmentMap,
		AudioClip,
		LuaScript,
		Font,
		PluginAssembly
	};

	// "Scene", "Prefab", ... ; "None" for AssetType::None and unknown values.
	std::string_view AssetTypeToString(AssetType type);
	// The type with the given name (exact, as written by AssetTypeToString); std::nullopt otherwise.
	std::optional<AssetType> AssetTypeFromString(std::string_view name);

}
