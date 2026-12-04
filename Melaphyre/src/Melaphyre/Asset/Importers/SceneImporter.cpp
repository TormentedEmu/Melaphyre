#include "mppch.h"
#include "SceneImporter.h"

#include "Melaphyre/Asset/SceneAsset.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	Result<Ref<Asset>> SceneImporter::Import(ImportContext& context) const
	{
		if (!FileSystem::Exists(context.SourcePath) || FileSystem::IsDirectory(context.SourcePath))
			return Error("the scene file does not exist");
		return std::static_pointer_cast<Asset>(CreateRef<SceneAsset>(context.SourcePath, context.AssetPath));
	}

}
