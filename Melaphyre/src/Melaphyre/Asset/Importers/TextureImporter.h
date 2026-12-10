#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Melaphyre {

	enum class SpriteMode : uint8_t
	{
		None = 0, // a plain texture
		Single,   // the whole image is one sprite (sub-asset key "Sprite")
		Grid      // a sheet cut into cells (keys "Sprite0", "Sprite1", ... row by row from the top-left)
	};

	// The sprite settings of the Texture importer (Docs/Design/UI.md §4.2).
	struct SpriteImportOptions
	{
		static constexpr uint32_t MaxSpritesPerTexture = 4096;

		SpriteMode Mode = SpriteMode::None;
		float PixelsPerUnit = 100.0f;
		glm::vec2 Pivot = glm::vec2(0.5f);
		glm::vec4 Border = glm::vec4(0.0f); // left, top, right, bottom in pixels
		glm::uvec2 CellSize = glm::uvec2(64);
		glm::uvec2 Offset = glm::uvec2(0);
		glm::uvec2 Spacing = glm::uvec2(0);

		static SpriteImportOptions FromSettings(const ImportSettings& settings);
		// The sprite settings alone (the Texture importer appends them to TextureImportOptions').
		static const ImportSettingsSchema& GetSchema();

		// The rects (x, y, width, height in pixels) of the sprites of an image of the given size: the
		// whole image (Single), the cells that fit entirely (Grid, at most MaxSpritesPerTexture), or none.
		std::vector<glm::vec4> ComputeRects(uint32_t imageWidth, uint32_t imageHeight) const;
		// ComputeRects(...)[index] without making the others (one sprite of a large sheet); nullopt past the end.
		std::optional<glm::vec4> ComputeRect(uint32_t imageWidth, uint32_t imageHeight, size_t index) const;
	};

	// PNG, JPEG, TGA and BMP files (8 or 16 bits per channel) as Texture2D assets, with their sprites as
	// sub-assets when SpriteMode is Single or Grid.
	class TextureImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "Texture"; }
		uint32_t GetVersion() const override { return 2; }
		AssetType GetAssetType() const override { return AssetType::Texture2D; }
		std::vector<std::string> GetExtensions() const override { return { ".png", ".jpg", ".jpeg", ".tga", ".bmp" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override;
		void ApplyDefaults(ImportSettings& settings, const ImportDefaults& defaults) const override;
		bool UsesImportCache() const override { return true; }
		bool SupportsBackgroundImport() const override { return true; }
		bool HasSubAssets() const override { return true; }
		Result<void> UpdateSubAssets(ImportContext& context) const override;
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
