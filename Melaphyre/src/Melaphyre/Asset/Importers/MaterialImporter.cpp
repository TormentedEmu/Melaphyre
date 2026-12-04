#include "mppch.h"
#include "MaterialImporter.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Material.h"

namespace Melaphyre {

	Result<Ref<Asset>> MaterialImporter::Import(ImportContext& context) const
	{
		std::vector<std::string> warnings;
		Result<MaterialProperties> properties = MaterialSerializer::LoadFromFile(context.SourcePath, context.Resolver, &warnings);
		for (const std::string& warning : warnings)
			context.Warn("{}", warning);
		if (properties.IsError())
			return Error(properties.GetError());
		return std::static_pointer_cast<Asset>(CreateRef<Material>(*properties, AssetPath::GetStem(context.AssetPath)));
	}

}
