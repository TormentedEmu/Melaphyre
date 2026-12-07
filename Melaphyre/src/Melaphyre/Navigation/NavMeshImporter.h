#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// Imports baked .navmesh files (navigation.bake writes them) as NavMeshData, validating every size and
	// index before anything reaches Detour (Docs/Design/Navigation.md §3). Reads through ImportContext, so
	// exported games find the file in their archive.
	class NavMeshImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "NavMesh"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::NavMesh; }
		std::vector<std::string> GetExtensions() const override { return { ".navmesh" }; }
		bool SupportsBackgroundImport() const override { return true; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
