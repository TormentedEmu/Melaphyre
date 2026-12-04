#include "mppch.h"
#include "ScriptAssetProvider.h"

#include "Melaphyre/Scene/Prefab.h"

namespace Melaphyre {

	Ref<Prefab> IScriptAssetProvider::LoadPrefab([[maybe_unused]] AssetHandle handle)
	{
		return nullptr;
	}

	std::optional<AssetHandle> IScriptAssetProvider::FindAsset([[maybe_unused]] std::string_view path, [[maybe_unused]] AssetType type)
	{
		return std::nullopt;
	}

	uint64_t IScriptAssetProvider::AddChangeListener(ChangeListener listener)
	{
		const uint64_t id = m_NextListenerId++;
		m_Listeners.emplace(id, std::move(listener));
		return id;
	}

	void IScriptAssetProvider::RemoveChangeListener(uint64_t id)
	{
		m_Listeners.erase(id);
	}

	void IScriptAssetProvider::NotifyScriptChanged(AssetHandle handle)
	{
		// Listeners may add or remove listeners while being notified.
		std::vector<uint64_t> ids;
		ids.reserve(m_Listeners.size());
		for (const auto& [id, listener] : m_Listeners)
			ids.push_back(id);
		for (uint64_t id : ids)
		{
			auto it = m_Listeners.find(id);
			if (it != m_Listeners.end())
			{
				ChangeListener listener = it->second;
				listener(handle);
			}
		}
	}

	void InMemoryScriptAssetProvider::SetScript(AssetHandle handle, std::string path, std::string source)
	{
		const bool replaced = m_Scripts.contains(handle);
		ScriptSource& script = m_Scripts[handle];
		script.Handle = handle;
		script.Path = std::move(path);
		script.Source = std::move(source);
		if (replaced)
			NotifyScriptChanged(handle);
	}

	void InMemoryScriptAssetProvider::RemoveScript(AssetHandle handle)
	{
		if (m_Scripts.erase(handle) > 0)
			NotifyScriptChanged(handle);
	}

	void InMemoryScriptAssetProvider::SetPrefab(AssetHandle handle, Ref<Prefab> prefab, std::string path)
	{
		m_Prefabs[handle] = PrefabEntry{ std::move(prefab), std::move(path) };
	}

	std::optional<ScriptSource> InMemoryScriptAssetProvider::LoadScript(AssetHandle handle)
	{
		auto it = m_Scripts.find(handle);
		if (it == m_Scripts.end())
			return std::nullopt;
		return it->second;
	}

	std::optional<AssetHandle> InMemoryScriptAssetProvider::FindScript(std::string_view path)
	{
		for (const auto& [handle, script] : m_Scripts)
		{
			if (script.Path == path)
				return AssetHandle(handle);
		}
		return std::nullopt;
	}

	std::vector<std::string> InMemoryScriptAssetProvider::GetScriptPaths()
	{
		std::vector<std::string> paths;
		paths.reserve(m_Scripts.size());
		for (const auto& [handle, script] : m_Scripts)
			paths.push_back(script.Path);
		std::sort(paths.begin(), paths.end());
		return paths;
	}

	Ref<Prefab> InMemoryScriptAssetProvider::LoadPrefab(AssetHandle handle)
	{
		auto it = m_Prefabs.find(handle);
		return it != m_Prefabs.end() ? it->second.Asset : nullptr;
	}

	std::optional<AssetHandle> InMemoryScriptAssetProvider::FindAsset(std::string_view path, AssetType type)
	{
		if (type == AssetType::LuaScript)
			return FindScript(path);
		if (type != AssetType::Prefab || path.empty())
			return std::nullopt;
		for (const auto& [handle, prefab] : m_Prefabs)
		{
			if (prefab.Path == path)
				return AssetHandle(handle);
		}
		return std::nullopt;
	}

}
