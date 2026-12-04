#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// Prefab files (.prefab), parsed by SceneSerializer with text references resolved.
	class PrefabImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "Prefab"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::Prefab; }
		std::vector<std::string> GetExtensions() const override { return { ".prefab" }; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
