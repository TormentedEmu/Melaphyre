#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class Prefab;

	// The text of one Lua script asset.
	struct ScriptSource
	{
		AssetHandle Handle = 0;
		// Project-relative path with forward slashes ("Assets/Scripts/Player.lua"): the chunk name
		// in error messages, the module name for require, and the class name (its stem).
		std::string Path;
		std::string Source; // UTF-8; a leading byte order mark is ignored
	};

	// What scripting needs from the asset system: script sources (behaviours, require), and prefabs
	// for Scene.Instantiate. The asset manager integration implements it; tests use
	// InMemoryScriptAssetProvider. Every function runs on the main thread.
	//
	// Implementations call NotifyScriptChanged() (on the main thread) when a script's source changes;
	// the definition cache re-evaluates it and its dependents (hot reload in edit mode), and running
	// scenes report that the change applies at the next Play.
	class IScriptAssetProvider
	{
	public:
		using ChangeListener = std::function<void(AssetHandle script)>;

		virtual ~IScriptAssetProvider() = default;

		// The source of a script asset; std::nullopt when the handle is not a known script.
		virtual std::optional<ScriptSource> LoadScript(AssetHandle handle) = 0;
		// The script at a project-relative path (exact, case-sensitive match on every OS).
		virtual std::optional<AssetHandle> FindScript(std::string_view path) = 0;
		// Every script path, for "did you mean" suggestions.
		virtual std::vector<std::string> GetScriptPaths() = 0;
		// A prefab asset; null when the handle is not a known prefab.
		virtual Ref<Prefab> LoadPrefab(AssetHandle handle);
		// Any asset of `type` at a project-relative path (Scene.Instantiate("Assets/Prefabs/Crate.prefab")).
		virtual std::optional<AssetHandle> FindAsset(std::string_view path, AssetType type);

		uint64_t AddChangeListener(ChangeListener listener);
		void RemoveChangeListener(uint64_t id);
	protected:
		void NotifyScriptChanged(AssetHandle handle);
	private:
		std::map<uint64_t, ChangeListener> m_Listeners;
		uint64_t m_NextListenerId = 1;
	};

	// Scripts and prefabs held in memory: tests, tools, and scenes built in code.
	class InMemoryScriptAssetProvider : public IScriptAssetProvider
	{
	public:
		// Adds or replaces a script; replacing one notifies the change listeners.
		void SetScript(AssetHandle handle, std::string path, std::string source);
		void RemoveScript(AssetHandle handle);
		// Adds or replaces a prefab, optionally reachable by path.
		void SetPrefab(AssetHandle handle, Ref<Prefab> prefab, std::string path = {});

		std::optional<ScriptSource> LoadScript(AssetHandle handle) override;
		std::optional<AssetHandle> FindScript(std::string_view path) override;
		std::vector<std::string> GetScriptPaths() override;
		Ref<Prefab> LoadPrefab(AssetHandle handle) override;
		std::optional<AssetHandle> FindAsset(std::string_view path, AssetType type) override;
	private:
		struct PrefabEntry
		{
			Ref<Prefab> Asset;
			std::string Path;
		};

		std::map<uint64_t, ScriptSource> m_Scripts;
		std::map<uint64_t, PrefabEntry> m_Prefabs;
	};

}
