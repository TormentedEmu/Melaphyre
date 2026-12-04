#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// C# plugin assemblies. They are registered by the plugin system (never found under Assets/, so
	// the importer claims no extension); the asset is the assembly's path.
	class PluginAssemblyImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "PluginAssembly"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::PluginAssembly; }
		std::vector<std::string> GetExtensions() const override { return {}; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
