#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Scripting/ScriptError.h"
#include "Melaphyre/Scripting/ScriptPropertySchema.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class IScriptAssetProvider;
	class LuaContext;

	// What a script is: a behaviour (its table declares Properties or lifecycle methods) or a module
	// for require (a table without either, or any other value).
	enum class ScriptKind : uint8_t
	{
		Behaviour = 0,
		Module
	};

	// What edit mode knows about a script asset: its properties schema (the inspector), the lifecycle
	// methods it implements, or the error that stops it from loading (file:line).
	struct ScriptClassInfo
	{
		AssetHandle Handle = 0;
		std::string Path;
		std::string ClassName;
		ScriptKind Kind = ScriptKind::Behaviour;
		// The Lua type the script's top level returned ("table" for behaviours and table modules). A
		// module that returns another value has a LoadError too: it cannot be attached as a behaviour.
		std::string ReturnedType;
		ScriptPropertySchema Schema;
		std::vector<std::string> Methods;
		std::vector<std::string> Warnings;
		std::optional<ScriptError> LoadError;
		std::set<AssetHandle> Dependencies; // modules it requires, directly or indirectly

		// A module that returns no table: valid for require, never a behaviour.
		bool IsValueModule() const { return Kind == ScriptKind::Module && ReturnedType != "table"; }
	};

	// Edit-mode script definitions and hot reload (Docs/Design/Scripting.md §17). Scripts are evaluated
	// in a scene-less Lua state on first request. When the provider reports a changed script, its
	// syntax is checked at once (errors go to the log), it and every script that requires it are
	// re-evaluated, and listeners hear about each changed definition. Running scenes keep the classes
	// they loaded at Play start: the change is reported once and applies at the next Play.
	class ScriptDefinitionCache
	{
	public:
		using ChangeListener = std::function<void(AssetHandle script)>;

		ScriptDefinitionCache();
		~ScriptDefinitionCache();

		ScriptDefinitionCache(const ScriptDefinitionCache&) = delete;
		ScriptDefinitionCache& operator=(const ScriptDefinitionCache&) = delete;

		// Subscribes to the provider's change notifications (null detaches).
		void SetAssetProvider(Ref<IScriptAssetProvider> provider);

		// The definition of a script asset (evaluated now if needed); null when the provider does not
		// know the asset.
		const ScriptClassInfo* GetClass(AssetHandle script);
		// Forgets every definition (they are re-evaluated on request).
		void Clear();

		// Syntax check only: the first error with its location, or nothing.
		static std::optional<ScriptError> CheckSyntax(std::string_view source, std::string_view path);

		uint64_t AddListener(ChangeListener listener);
		void RemoveListener(uint64_t id);

		// Called by the provider subscription; public for providers that report changes directly.
		void OnScriptChanged(AssetHandle script);
	private:
		bool EnsureContext();
		ScriptClassInfo Evaluate(AssetHandle script);
	private:
		Ref<IScriptAssetProvider> m_Provider;
		uint64_t m_ProviderListener = 0;
		Scope<LuaContext> m_Context;
		std::unordered_map<AssetHandle, ScriptClassInfo> m_Classes;
		std::map<uint64_t, ChangeListener> m_Listeners;
		uint64_t m_NextListenerId = 1;
		std::unordered_set<AssetHandle> m_ReportedWhilePlaying;
	};

}
