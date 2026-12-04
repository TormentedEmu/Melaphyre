#include "mppch.h"
#include "LuaModuleLoader.h"

#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"

namespace Melaphyre {

	namespace {

		// Dotted identifiers only: no "..", slashes, backslashes or drive letters.
		bool IsValidModuleName(std::string_view name)
		{
			if (name.empty() || name.size() > 256)
				return false;
			bool segmentStart = true;
			for (const char character : name)
			{
				const bool letter = (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || character == '_';
				const bool digit = character >= '0' && character <= '9';
				if (character == '.')
				{
					if (segmentStart)
						return false;
					segmentStart = true;
					continue;
				}
				if (!letter && !(digit && !segmentStart))
					return false;
				segmentStart = false;
			}
			return !segmentStart;
		}

		std::string ModulePath(std::string_view name)
		{
			std::string path(name);
			std::replace(path.begin(), path.end(), '.', '/');
			return path;
		}

		// Converts "Assets/Scripts/Utils.lua" (or .../Utils/init.lua) back to "Scripts.Utils".
		std::string ModuleNameOf(std::string_view path)
		{
			constexpr std::string_view Prefix = "Assets/";
			if (path.substr(0, Prefix.size()) == Prefix)
				path.remove_prefix(Prefix.size());
			for (std::string_view suffix : { std::string_view("/init.lua"), std::string_view(".lua") })
			{
				if (path.size() > suffix.size() && path.substr(path.size() - suffix.size()) == suffix)
				{
					path.remove_suffix(suffix.size());
					break;
				}
			}
			std::string name(path);
			std::replace(name.begin(), name.end(), '/', '.');
			return name;
		}

	}

	LuaModuleLoader::LuaModuleLoader(LuaContext& context)
		: m_Context(context)
	{
	}

	void LuaModuleLoader::Initialize(lua_State* L)
	{
		lua_createtable(L, 0, 16);
		m_CacheRef = luaL_ref(L, LUA_REGISTRYINDEX);
	}

	int LuaModuleLoader::Require(lua_State* L)
	{
		if (lua_type(L, 1) != LUA_TSTRING)
			ScriptRaise(L, "bad argument #1 to 'require' (string expected, got {})", LuaTypeName(L, 1));
		const std::string name(LuaStringView(L, 1));
		return LuaContext::From(L).GetModules().RequireModule(L, name);
	}

	int LuaModuleLoader::RequireModule(lua_State* L, std::string_view name)
	{
		if (!IsValidModuleName(name))
			ScriptRaise(L, "require: invalid module name '{}' (use dotted names such as 'Scripts.Utils')", name);

		lua_rawgeti(L, LUA_REGISTRYINDEX, m_CacheRef);
		const int cache = lua_gettop(L);
		lua_pushlstring(L, name.data(), name.size());
		if (lua_rawget(L, cache) != LUA_TNIL)
		{
			if (auto handle = m_Handles.find(std::string(name)); handle != m_Handles.end())
				RecordDependency(handle->second);
			return 1;
		}
		lua_pop(L, 1);

		if (std::find(m_Loading.begin(), m_Loading.end(), name) != m_Loading.end())
		{
			std::string chain;
			for (const std::string& loading : m_Loading)
				chain += loading + " -> ";
			ScriptRaise(L, "require: circular dependency {}{}", chain, name);
		}

		IScriptAssetProvider* assets = m_Context.GetAssets();
		if (!assets)
			ScriptRaise(L, "module '{}' not found (no script assets are available)", name);

		const std::string base = "Assets/" + ModulePath(name);
		const std::string candidates[] = { base + ".lua", base + "/init.lua" };
		std::optional<AssetHandle> handle;
		std::string path;
		for (const std::string& candidate : candidates)
		{
			if ((handle = assets->FindScript(candidate)))
			{
				path = candidate;
				break;
			}
		}
		if (!handle)
		{
			// Windows would accept a wrong case that fails on Linux and macOS: suggest the exact name.
			for (const std::string& known : assets->GetScriptPaths())
			{
				for (const std::string& candidate : candidates)
				{
					if (StringUtils::EqualsIgnoreCase(known, candidate))
						ScriptRaise(L, "module '{}' not found; did you mean '{}'?", name, ModuleNameOf(known));
				}
			}
			ScriptRaise(L, "module '{}' not found (looked for {}, {})", name, candidates[0], candidates[1]);
		}

		std::optional<ScriptSource> source = assets->LoadScript(*handle);
		if (!source)
			ScriptRaise(L, "module '{}': {} could not be read", name, path);

		// Undone on success and when an error unwinds this frame (Lua errors are C++ exceptions).
		struct LoadingGuard
		{
			std::vector<std::string>& Loading;
			~LoadingGuard() { Loading.pop_back(); }
		};
		m_Loading.emplace_back(name);
		LoadingGuard loadingGuard{ m_Loading };
		RecordDependency(*handle);
		OwnerScope owner(*this, *handle);

		m_Context.LoadChunk(L, source->Source, source->Path);
		lua_pushlstring(L, name.data(), name.size());
		lua_call(L, 1, 1);
		if (lua_isnil(L, -1))
		{
			lua_pop(L, 1);
			lua_pushboolean(L, 1);
		}
		lua_pushlstring(L, name.data(), name.size());
		lua_pushvalue(L, -2);
		lua_rawset(L, cache);
		m_Handles[std::string(name)] = *handle;
		return 1;
	}

	void LuaModuleLoader::RecordDependency(AssetHandle module)
	{
		if (!m_Owners.empty() && m_Owners.back() != module)
			m_Dependencies[m_Owners.back()].insert(module);
	}

	LuaModuleLoader::OwnerScope::OwnerScope(LuaModuleLoader& loader, AssetHandle owner)
		: m_Loader(loader)
	{
		m_Loader.m_Owners.push_back(owner);
	}

	LuaModuleLoader::OwnerScope::~OwnerScope()
	{
		m_Loader.m_Owners.pop_back();
	}

	std::set<AssetHandle> LuaModuleLoader::GetDependencies(AssetHandle owner) const
	{
		std::set<AssetHandle> result;
		std::vector<AssetHandle> pending = { owner };
		while (!pending.empty())
		{
			const AssetHandle current = pending.back();
			pending.pop_back();
			auto it = m_Dependencies.find(current);
			if (it == m_Dependencies.end())
				continue;
			for (AssetHandle dependency : it->second)
			{
				if (dependency != owner && result.insert(dependency).second)
					pending.push_back(dependency);
			}
		}
		return result;
	}

}
