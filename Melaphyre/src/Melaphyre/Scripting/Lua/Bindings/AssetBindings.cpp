#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

#include <charconv>

// Assets: finding and loading assets of the active asset manager by path, id or reference (Docs/
// Architecture.md §4.7). Materials come back as Material objects, everything else as Asset.

namespace Melaphyre {

	namespace {

		std::optional<uint64_t> ParseID(std::string_view text)
		{
			uint64_t id = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
			if (text.empty() || error != std::errc() || end != text.data() + text.size())
				return std::nullopt;
			return id;
		}

		// The type filter argument of Assets.Load/Find (None when absent).
		AssetType ToTypeFilter(lua_State* L, const sol::optional<std::string>& name, std::string_view what)
		{
			if (!name)
				return AssetType::None;
			if (std::optional<AssetType> type = AssetTypeFromString(*name); type && *type != AssetType::None)
				return *type;
			std::vector<std::string> names;
			for (AssetType type : { AssetType::Scene, AssetType::Prefab, AssetType::Model, AssetType::StaticMesh, AssetType::Material, AssetType::Texture2D, AssetType::EnvironmentMap, AssetType::AudioClip, AssetType::LuaScript, AssetType::Font, AssetType::PluginAssembly })
				names.emplace_back(AssetTypeToString(type));
			ScriptRaise(L, "{}: unknown asset type '{}'{}", what, *name, LuaBinding::Suggest(*name, names));
		}

		// The registered asset `reference` names (with its type), or nullopt.
		std::optional<std::pair<AssetHandle, AssetType>> Find(lua_State* L, const sol::stack_object& reference, AssetType filter, std::string_view what)
		{
			std::optional<AssetHandle> handle = ResolveAssetArgument(L, reference.stack_index(), filter, what);
			if (!handle)
				return std::nullopt;
			const AssetType type = AssetManager::GetActive().GetAssetType(*handle);
			if (type == AssetType::None || (filter != AssetType::None && type != filter))
				return std::nullopt;
			return std::pair{ *handle, type };
		}

		sol::stack_count FindAsset(sol::stack_object reference, sol::optional<std::string> type, sol::this_state state)
		{
			LuaContext::RequireScene(state, "Assets.Find");
			const AssetType filter = ToTypeFilter(state, type, "Assets.Find");
			std::optional<std::pair<AssetHandle, AssetType>> found = Find(state, reference, filter, "Assets.Find");
			if (found)
				PushAssetReference(state, found->first, found->second);
			else
				lua_pushnil(state);
			return sol::stack_count(1);
		}

		sol::stack_count LoadAsset(sol::stack_object reference, sol::optional<std::string> type, sol::this_state state)
		{
			LuaContext::RequireScene(state, "Assets.Load");
			const AssetType filter = ToTypeFilter(state, type, "Assets.Load");
			std::optional<std::pair<AssetHandle, AssetType>> found = Find(state, reference, filter, "Assets.Load");
			// A failed import is logged by the asset manager (with the file); scripts get nil.
			if (found && AssetManager::GetAsset(found->first))
				PushAssetReference(state, found->first, found->second);
			else
				lua_pushnil(state);
			return sol::stack_count(1);
		}

	}

	std::optional<ScriptAsset> ToAssetReference(lua_State* L, int index)
	{
		if (lua_type(L, index) != LUA_TUSERDATA)
			return std::nullopt;
		if (sol::stack::check<ScriptAsset>(L, index, &sol::no_panic))
			return sol::stack::get<const ScriptAsset&>(L, index);
		if (sol::stack::check<ScriptMaterial>(L, index, &sol::no_panic))
			return ScriptAsset{ sol::stack::get<const ScriptMaterial&>(L, index).Handle, AssetType::Material };
		return std::nullopt;
	}

	void PushAssetReference(lua_State* L, AssetHandle handle, AssetType type)
	{
		if (!handle.IsValid())
		{
			lua_pushnil(L);
			return;
		}
		// References without a type (generic Asset properties) take the asset's own.
		if (type == AssetType::None)
			type = AssetManager::GetActive().GetAssetType(handle);
		if (type == AssetType::Material)
			sol::stack::push(L, ScriptMaterial{ handle });
		else
			sol::stack::push(L, ScriptAsset{ handle, type });
	}

	std::optional<AssetHandle> ResolveAssetArgument(lua_State* L, int index, AssetType type, std::string_view what)
	{
		if (std::optional<ScriptAsset> asset = ToAssetReference(L, index))
			return asset->Handle;
		if (lua_type(L, index) == LUA_TSTRING)
		{
			const std::string_view text = LuaStringView(L, index);
			if (std::optional<uint64_t> id = ParseID(text))
				return *id != 0 ? std::optional<AssetHandle>(*id) : std::nullopt;
			AssetManagerBase& manager = AssetManager::GetActive();
			if (Result<AssetHandle> handle = manager.ResolveReference(text, type); handle.IsOk())
				return *handle;
			// An asset of another type: callers name both types in their error.
			if (type != AssetType::None)
			{
				if (Result<AssetHandle> handle = manager.ResolveReference(text, AssetType::None); handle.IsOk())
					return *handle;
			}
			return std::nullopt;
		}
		ScriptRaise(L, "{} expects an asset path, an id or an Asset (got {})", what, LuaTypeName(L, index));
	}

	void RegisterAssetBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Assets", "The project's assets: find and load them by path (\"Assets/Materials/Red.mat\", \"Builtin/Cube\", \"Assets/Models/Crate.glb#Mesh0\"), id or Asset.")
			.Function("Find", "(reference: string|Asset, type?: string): Asset|Material|nil",
				"The asset a path, id or Asset refers to, without loading it; nil when there is none (or it is not of type, e.g. \"Prefab\"). Materials are returned as Material.", &FindAsset)
			.Function("Load", "(reference: string|Asset, type?: string): Asset|Material|nil",
				"Like Find, and loads (imports) the asset now; nil when it does not exist or fails to load (the reason is logged).", &LoadAsset);
	}

}
