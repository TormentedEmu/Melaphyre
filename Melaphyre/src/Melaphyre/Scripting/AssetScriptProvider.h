#pragma once

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"

#include <unordered_set>

namespace Melaphyre {

	// Script sources, prefabs and asset lookups from the active asset manager (the provider the
	// engine installs; tests use InMemoryScriptAssetProvider). Script paths are the asset reference
	// texts ("Assets/Scripts/Player.lua").
	class AssetScriptProvider : public IScriptAssetProvider
	{
	public:
		std::optional<ScriptSource> LoadScript(AssetHandle handle) override;
		std::optional<AssetHandle> FindScript(std::string_view path) override;
		std::vector<std::string> GetScriptPaths() override;
		Ref<Prefab> LoadPrefab(AssetHandle handle) override;
		std::optional<AssetHandle> FindAsset(std::string_view path, AssetType type) override;

		// Forwards asset changes: a reloaded or removed script triggers hot reload of its dependents.
		// Other assets are ignored (memory materials come and go with every Play).
		void OnAssetEvent(AssetEvent event, AssetHandle handle);
	private:
		// Scripts LoadScript served: a removed asset's type is gone with it.
		std::unordered_set<AssetHandle> m_ServedScripts;
	};

}
