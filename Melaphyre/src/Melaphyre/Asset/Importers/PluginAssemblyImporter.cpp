#include "mppch.h"
#include "PluginAssemblyImporter.h"

#include "Melaphyre/Asset/PluginAssembly.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	Result<Ref<Asset>> PluginAssemblyImporter::Import(ImportContext& context) const
	{
		if (!FileSystem::Exists(context.SourcePath) || FileSystem::IsDirectory(context.SourcePath))
			return Error("the plugin assembly does not exist");
		return std::static_pointer_cast<Asset>(CreateRef<PluginAssembly>(context.SourcePath));
	}

}
