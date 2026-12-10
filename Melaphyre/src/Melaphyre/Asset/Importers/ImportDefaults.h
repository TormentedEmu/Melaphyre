#pragma once

#include "Melaphyre/Asset/Texture/TextureCompression.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <string_view>

namespace Melaphyre {

	class ImportSettings;

	// What a project decides for every texture it imports (Project Settings ▸ Assets,
	// Docs/Design/AssetPipeline.md §4.2): textures of their own and the textures inside models. The asset
	// manager applies it to the settings of each import, so the import cache keys hold the values used.
	struct ImportDefaults
	{
		// The value of a texture's compression setting that follows the project.
		static constexpr std::string_view ProjectChoice = "Project";
		static constexpr uint32_t MinTextureSize = 32;
		static constexpr uint32_t MaxTextureSizeLimit = 16384;

		// The compression of textures whose own setting is "Project".
		TextureCompressionQuality TextureCompression = TextureCompressionQuality::None;
		// No texture is imported larger than this (a power of two), whatever its own maximum size.
		uint32_t MaxTextureSize = MaxTextureSizeLimit;

		// Fails with a message naming the first setting out of range.
		Result<void> Validate() const;
		// Resolves a texture's compression and size settings (the importers name them differently).
		// `compressible` is false for textures that stay uncompressed unless they ask for it.
		void ApplyToTextures(ImportSettings& settings, std::string_view compressionSetting, std::string_view maxSizeSetting, bool compressible) const;

		bool operator==(const ImportDefaults& other) const = default;
	};

}
