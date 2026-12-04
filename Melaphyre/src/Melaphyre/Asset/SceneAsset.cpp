#include "mppch.h"
#include "SceneAsset.h"

#include "Melaphyre/Scene/SceneSerializer.h"

namespace Melaphyre {

	Result<Ref<Scene>> SceneAsset::Load(const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings) const
	{
		SceneLoadOptions options;
		options.Resolver = resolver;
		options.Warnings = warnings;
		Result<Ref<Scene>> scene = SceneSerializer::LoadFromFile(m_FilePath, options);
		if (scene.IsError())
			return Error("{}: {}", m_AssetPath, scene.GetError());
		return scene;
	}

}
