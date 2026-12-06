#include "mppch.h"
#include "AnimatorControllerImporter.h"

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetPath.h"

namespace Melaphyre {

	Result<Ref<Asset>> AnimatorControllerImporter::Import(ImportContext& context) const
	{
		std::vector<std::string> warnings;
		Result<AnimatorControllerData> data = AnimatorControllerSerializer::LoadFromFile(context.SourcePath, context.Resolver, &warnings);
		for (const std::string& warning : warnings)
			context.Warn("{}", warning);
		if (data.IsError())
			return Error(data.GetError());
		return std::static_pointer_cast<Asset>(CreateRef<AnimatorController>(std::move(*data), AssetPath::GetStem(context.AssetPath)));
	}

}
