#pragma once

#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"

#include <span>
#include <string_view>

namespace Melaphyre {

	// TrueType fonts (.ttf, .ttc, and .otf files with TrueType outlines) as Font assets with a
	// signed-distance atlas (Docs/Design/Assets.md §14). CFF-flavoured OpenType fonts are refused:
	// stb_truetype's SDF generator ignores their cubic curves.
	//
	// stb_truetype trusts its input. FontValidator checks everything stb_truetype reads (tables,
	// the selected character map, every baked glyph outline, kern; GPOS kerning is dropped when its
	// structure is unsafe) and glyph bitmap sizes are bounded before rasterization.
	class FontImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "Font"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::Font; }
		std::vector<std::string> GetExtensions() const override { return { ".ttf", ".ttc", ".otf" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override;
		bool UsesImportCache() const override { return true; }
		bool SupportsBackgroundImport() const override { return true; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;

		// The import itself, from bytes (the built-in fonts use it too). Warnings (missing glyphs) are
		// appended to `warnings`.
		static Result<Ref<Font>> ImportFromMemory(std::span<const uint8_t> bytes, const ImportSettings& settings, std::string name, std::vector<std::string>* warnings = nullptr);
		static ImportSettings GetDefaultSettings();
	};

}
