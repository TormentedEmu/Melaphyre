#include "mppch.h"
#include "LuaScriptImporter.h"

#include "Melaphyre/Asset/LuaScript.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

namespace Melaphyre {

	Result<Ref<Asset>> LuaScriptImporter::Import(ImportContext& context) const
	{
		Result<std::string> source = VirtualFileSystem::ReadText(context.SourcePath);
		if (source.IsError())
			return Error(source.GetError());
		return std::static_pointer_cast<Asset>(CreateRef<LuaScript>(std::move(*source), context.AssetPath));
	}

}
