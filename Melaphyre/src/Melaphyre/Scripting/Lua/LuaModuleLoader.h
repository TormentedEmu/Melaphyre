#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace Melaphyre {

	class LuaContext;

	// require for scripts (Docs/Design/Scripting.md §7). Lua's package library is never opened
	// (package.loaded holds the real globals); modules resolve "Scripts.Utils" to
	// Assets/Scripts/Utils.lua or Assets/Scripts/Utils/init.lua through the script asset provider,
	// case-exact on every OS. Each module runs once per state in its own environment; its result is
	// cached. Dependencies are recorded for hot reload.
	class LuaModuleLoader
	{
	public:
		explicit LuaModuleLoader(LuaContext& context);

		// Creates the module cache (inside a protected call).
		void Initialize(lua_State* L);

		// The require function published in the Sandbox.
		static int Require(lua_State* L);

		// Script assets loaded while `owner` (a behaviour class or a module) evaluates are recorded as
		// its dependencies. Scopes nest.
		class OwnerScope
		{
		public:
			OwnerScope(LuaModuleLoader& loader, AssetHandle owner);
			~OwnerScope();

			OwnerScope(const OwnerScope&) = delete;
			OwnerScope& operator=(const OwnerScope&) = delete;
		private:
			LuaModuleLoader& m_Loader;
		};

		// Every module `owner` depends on, directly or through other modules.
		std::set<AssetHandle> GetDependencies(AssetHandle owner) const;
	private:
		int RequireModule(lua_State* L, std::string_view name);
		void RecordDependency(AssetHandle module);
	private:
		LuaContext& m_Context;
		int m_CacheRef = -2; // LUA_NOREF
		std::vector<std::string> m_Loading;                  // modules being loaded, outermost first
		std::vector<AssetHandle> m_Owners;                   // OwnerScope stack
		std::unordered_map<std::string, AssetHandle> m_Handles; // module name -> script asset
		std::unordered_map<AssetHandle, std::set<AssetHandle>> m_Dependencies;
	};

}
