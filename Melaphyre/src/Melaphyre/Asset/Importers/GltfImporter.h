#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// glTF 2.0 (.gltf with external or embedded buffers, .glb) as a Model asset with Mesh<i>,
	// Material<i>, Texture<t>, Skeleton<i> and Animation<i> sub-assets (Docs/Design/Assets.md §6, §11;
	// skins and animations: Docs/Design/Animation.md §3). Sub-assets import
	// lazily: loading one mesh processes only that mesh; the parsed file is shared through the
	// ImportCache. Partial failures (one primitive, one image) are reported and the rest imports.
	class GltfImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "glTF"; }
		uint32_t GetVersion() const override { return 2; }
		AssetType GetAssetType() const override { return AssetType::Model; }
		std::vector<std::string> GetExtensions() const override { return { ".gltf", ".glb" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override;
		void ApplyDefaults(ImportSettings& settings, const ImportDefaults& defaults) const override;

		bool UsesImportCache() const override { return true; }
		bool SupportsBackgroundImport() const override { return true; }
		bool HasSubAssets() const override { return true; }
		Result<void> UpdateSubAssets(ImportContext& context) const override;
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
