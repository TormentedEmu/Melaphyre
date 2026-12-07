#pragma once

#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace Melaphyre {

	// Assets are referenced by a stable 64-bit handle stored in the asset's .meta file
	// (Docs/Architecture.md §4.7). This header and Asset.h are the dependency-free identity layer:
	// lower modules (Reflection, Scene) include them without depending on the rest of Asset/.
	//
	// Handle ranges:
	//   0                       no asset
	//   1 ... 1023              built-in assets (BuiltinAssets.h), stable forever
	//   1024 ... 2^63 - 1       project assets and sub-assets (written in .meta files)
	//   bit 63 set              memory assets created at run time, never serialized
	using AssetHandle = UUID;

	inline constexpr uint64_t FirstUserAssetHandle = 1024;
	inline constexpr uint64_t MemoryAssetHandleBit = 1ull << 63;

	constexpr bool IsBuiltinAssetHandle(AssetHandle handle)
	{
		return static_cast<uint64_t>(handle) != 0 && static_cast<uint64_t>(handle) < FirstUserAssetHandle;
	}

	constexpr bool IsMemoryAssetHandle(AssetHandle handle)
	{
		return (static_cast<uint64_t>(handle) & MemoryAssetHandleBit) != 0;
	}

	// A handle that may be written to files: a project asset or sub-asset.
	constexpr bool IsPersistentAssetHandle(AssetHandle handle)
	{
		return static_cast<uint64_t>(handle) >= FirstUserAssetHandle && !IsMemoryAssetHandle(handle);
	}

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
		PluginAssembly,
		Skeleton,
		AnimationClip,
		AnimatorController,
		Sprite,
		SurfaceShader,
		NavMesh
	};

	// The highest AssetType value (for loops over every type).
	inline constexpr AssetType LastAssetType = AssetType::NavMesh;

	// "Scene", "Prefab", ... ; "None" for AssetType::None and unknown values.
	std::string_view AssetTypeToString(AssetType type);
	// The type with the given name (exact, as written by AssetTypeToString); std::nullopt otherwise.
	std::optional<AssetType> AssetTypeFromString(std::string_view name);

}
