#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// FBX (binary and ASCII, 6100-7700) through ufbx as a Model asset with Mesh<i>, Material<i>,
	// Texture<i>, Skeleton<i> and Animation<i> sub-assets, like glTF (Docs/Design/AssetPipeline.md §6):
	// files arrive in the engine's frame (right-handed, +Y up, metres) whatever their axes and units,
	// skins keep their four strongest influences, and every animation stack is baked into linear
	// keys that the Animator plays. Sub-assets import lazily; the parsed file is shared through the
	// ImportCache. Untrusted input: ufbx's own limits plus the engine's budgets.
	class FbxImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "FBX"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::Model; }
		std::vector<std::string> GetExtensions() const override { return { ".fbx" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override;
		void ApplyDefaults(ImportSettings& settings, const ImportDefaults& defaults) const override;
		bool UsesImportCache() const override { return true; }
		bool SupportsBackgroundImport() const override { return true; }
		bool HasSubAssets() const override { return true; }
		Result<void> UpdateSubAssets(ImportContext& context) const override;
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
