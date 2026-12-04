#include "mppch.h"
#include "PrefabImporter.h"

#include "Melaphyre/Scene/SceneSerializer.h"

namespace Melaphyre {

	Result<Ref<Asset>> PrefabImporter::Import(ImportContext& context) const
	{
		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Resolver = context.Resolver;
		options.Warnings = &warnings;
		Result<Ref<Prefab>> prefab = SceneSerializer::LoadPrefabFromFile(context.SourcePath, options);
		for (const std::string& warning : warnings)
			context.Warn("{}", warning);
		if (prefab.IsError())
			return Error(prefab.GetError());
		return std::static_pointer_cast<Asset>(*prefab);
	}

}
