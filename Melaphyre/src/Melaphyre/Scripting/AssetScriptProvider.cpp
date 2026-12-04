#include "mppch.h"
#include "AssetScriptProvider.h"

#include "Melaphyre/Asset/LuaScript.h"
#include "Melaphyre/Scene/Prefab.h"

namespace Melaphyre {

	std::optional<ScriptSource> AssetScriptProvider::LoadScript(AssetHandle handle)
	{
		Ref<LuaScript> script = AssetManager::GetAsset<LuaScript>(handle);
		if (!script)
			return std::nullopt;

		m_ServedScripts.insert(handle);
		ScriptSource source;
		source.Handle = handle;
		source.Path = AssetManager::GetActive().GetReferenceText(handle);
		if (source.Path.empty())
			source.Path = script->GetName();
		source.Source = script->GetSource();
		return source;
	}

	std::optional<AssetHandle> AssetScriptProvider::FindScript(std::string_view path)
	{
		Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference(path, AssetType::LuaScript);
		if (handle.IsError())
			return std::nullopt;
		return *handle;
	}

	std::vector<std::string> AssetScriptProvider::GetScriptPaths()
	{
		AssetManagerBase& manager = AssetManager::GetActive();
		std::vector<std::string> paths;
		for (AssetHandle handle : manager.GetAllAssets(AssetType::LuaScript))
		{
			std::string path = manager.GetReferenceText(handle);
			if (!path.empty())
				paths.push_back(std::move(path));
		}
		std::sort(paths.begin(), paths.end());
		return paths;
	}

	Ref<Prefab> AssetScriptProvider::LoadPrefab(AssetHandle handle)
	{
		return AssetManager::GetAsset<Prefab>(handle);
	}

	std::optional<AssetHandle> AssetScriptProvider::FindAsset(std::string_view path, AssetType type)
	{
		Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference(path, type);
		if (handle.IsError())
			return std::nullopt;
		return *handle;
	}

	void AssetScriptProvider::OnAssetEvent(AssetEvent event, AssetHandle handle)
	{
		// Only scripts matter. A removed asset may already be gone from the manager, so removals
		// count for the scripts this provider served.
		const bool isScript = AssetManager::GetActive().GetAssetType(handle) == AssetType::LuaScript;
		const bool wasServed = event == AssetEvent::Removed && m_ServedScripts.erase(handle) > 0;
		if (isScript || wasServed)
			NotifyScriptChanged(handle);
	}

}
