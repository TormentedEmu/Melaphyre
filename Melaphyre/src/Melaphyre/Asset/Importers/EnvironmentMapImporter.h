#pragma once

#include "Melaphyre/Asset/EnvironmentMap.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"

#include <span>

namespace Melaphyre {

	// Radiance HDR (.hdr) equirectangular panoramas as EnvironmentMap assets (Docs/Design/Assets.md
	// §12.3): linear RGB, downsampled to MaxSourceWidth, sanitized (non-finite and negative values
	// become 0, values clamp to the half-float maximum 65504) and stored as RGBA16_FLOAT.
	class EnvironmentMapImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "EnvironmentMap"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::EnvironmentMap; }
		std::vector<std::string> GetExtensions() const override { return { ".hdr" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override;
		bool UsesImportCache() const override { return true; }
		bool SupportsBackgroundImport() const override { return true; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;

		// The import itself, from bytes (built-in skies use it too).
		static Result<Ref<EnvironmentMap>> ImportFromMemory(std::span<const uint8_t> bytes, const ImportSettings& settings);
		// "Auto": clamp(largest power of two <= width / 4, 64, 1024).
		static uint32_t ResolveCubeSize(std::string_view setting, uint32_t width);
	};

}
