#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// Material files (.mat), see MaterialSerializer.
	class MaterialImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "Material"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::Material; }
		std::vector<std::string> GetExtensions() const override { return { ".mat" }; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
