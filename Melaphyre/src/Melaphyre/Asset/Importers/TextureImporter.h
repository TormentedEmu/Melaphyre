#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// PNG, JPEG, TGA and BMP files (8 or 16 bits per channel) as Texture2D assets.
	class TextureImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "Texture"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::Texture2D; }
		std::vector<std::string> GetExtensions() const override { return { ".png", ".jpg", ".jpeg", ".tga", ".bmp" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override;
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
