#include "mppch.h"
#include "SceneAsset.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Scene/PrefabInstance.h"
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
		// Prefabs may have changed since the scene was saved.
		static_cast<void>(PrefabInstance::UpdateAll(**scene));
		return scene;
	}

	Result<AssetHandle> SceneAsset::FindByName(std::string_view name)
	{
		const AssetManagerBase& manager = AssetManager::GetActive();
		std::vector<AssetHandle> handles;
		std::vector<std::string> paths;
		for (AssetHandle handle : manager.GetAllAssets(AssetType::Scene))
		{
			const std::string path = manager.GetReferenceText(handle);
			if (AssetPath::GetStem(path) != name)
				continue;
			handles.push_back(handle);
			paths.push_back(fmt::format("'{}'", path));
		}
		if (handles.empty())
			return Error("there is no scene '{}' (give a path such as \"Assets/Scenes/Level2.scene\" or a scene name)", name);
		if (handles.size() > 1)
		{
			std::sort(paths.begin(), paths.end());
			return Error("'{}' names several scenes ({}); use the path", name, fmt::join(paths, ", "));
		}
		return handles.front();
	}

}
