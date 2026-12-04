#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// Scene files (.scene): a reference that SceneAsset::Load() parses on demand.
	class SceneImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "Scene"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::Scene; }
		std::vector<std::string> GetExtensions() const override { return { ".scene" }; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
