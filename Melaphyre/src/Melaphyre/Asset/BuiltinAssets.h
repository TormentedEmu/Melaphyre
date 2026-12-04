#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Melaphyre {

	struct BuiltinAssetInfo
	{
		AssetHandle Handle = 0;
		std::string_view Name; // referenced as "Builtin/<Name>"
		AssetType Type = AssetType::None;
		std::string_view ResourcePath; // file under the engine's Resources directory ("" = generated)
	};

	// Assets every project has, with handles below FirstUserAssetHandle that never change
	// (Docs/Design/Assets.md §10). Generated ones (meshes, the default material, 1x1 textures) are
	// created in memory; file-backed ones (fonts, skies) are imported from the engine's Resources
	// directory when first requested.
	class BuiltinAssets
	{
	public:
		static constexpr std::string_view ReferencePrefix = "Builtin/";

		static constexpr AssetHandle Cube = 1;
		static constexpr AssetHandle Sphere = 2;
		static constexpr AssetHandle Plane = 3;
		static constexpr AssetHandle Quad = 4;
		static constexpr AssetHandle Cylinder = 5;
		static constexpr AssetHandle Capsule = 6;
		static constexpr AssetHandle Cone = 7;
		static constexpr AssetHandle Torus = 8;
		static constexpr AssetHandle DefaultMaterial = 16;
		static constexpr AssetHandle White = 32;
		static constexpr AssetHandle Black = 33;
		static constexpr AssetHandle FlatNormal = 34;
		static constexpr AssetHandle Inter = 64;
		static constexpr AssetHandle JetBrainsMono = 65;
		static constexpr AssetHandle DefaultSky = 96;
		static constexpr AssetHandle StudioSmall = 97;
		static constexpr AssetHandle VeniceSunset = 98;

		static std::span<const BuiltinAssetInfo> GetAll();
		static const BuiltinAssetInfo* Find(AssetHandle handle);
		// By name ("Cube") or reference ("Builtin/Cube"); exact case.
		static const BuiltinAssetInfo* Find(std::string_view name);
		// "Builtin/Cube", or "" for handles that are not built-in assets.
		static std::string GetReference(AssetHandle handle);

		// Creates a new instance of a built-in asset (with its handle set). File-backed assets are read
		// from `resourcesDirectory`.
		static Result<Ref<Asset>> Create(AssetHandle handle, const std::filesystem::path& resourcesDirectory);
	};

}
