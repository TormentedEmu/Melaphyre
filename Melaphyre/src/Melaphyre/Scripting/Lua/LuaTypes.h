#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"

#include <entt/entt.hpp>

#include <string>
#include <string_view>
#include <vector>

// C++ payloads of the Lua types that are not plain glm values (Docs/Design/Scripting.md §11–12).

namespace Melaphyre {

	class Entity;
	class Scene;
	class Value;

	// Lua `Color`: a distinct type so it does not alias glm::vec4 (sol2 maps types one to one).
	struct ScriptColor
	{
		float r = 0.0f;
		float g = 0.0f;
		float b = 0.0f;
		float a = 1.0f;

		bool operator==(const ScriptColor&) const = default;
	};

	// Lua `Entity`: one interned userdata per live entity (PushEntity), so rawequal, == and table keys
	// work. The scene is the context's scene.
	struct ScriptEntity
	{
		entt::entity Handle = entt::null;
		UUID ID = 0;
		std::string DestroyedName; // set when the entity is destroyed, for error messages
	};

	// Lua `Transform`: Unity-style access to an entity's transform (world and local).
	struct ScriptTransform
	{
		entt::entity Handle = entt::null;
		UUID ID = 0; // the entity's ID: handles are reused
	};

	// Lua `Asset`: a reference to an asset by handle.
	struct ScriptAsset
	{
		AssetHandle Handle = 0;
		AssetType Type = AssetType::None;
	};

	// Return types of bindings, pushed by the customization points below.
	struct LuaEntityRef
	{
		entt::entity Handle = entt::null; // null pushes nil
	};

	struct LuaEntityList
	{
		std::vector<entt::entity> Handles; // pushed as a new array
	};

	// Pushes the interned Entity userdata of `handle` in the context's scene, or nil for entt::null.
	// Inside a protected call (it may allocate).
	void PushEntity(lua_State* L, entt::entity handle);

	// The live entity behind `entity`; raises "attempt to use a destroyed entity" otherwise. `what`
	// names the API for "needs a running scene" errors.
	Entity ResolveEntity(lua_State* L, const ScriptEntity& entity, std::string_view what);

	// True while the entity exists (its handle is valid and still names the same entity).
	bool IsLive(Scene& scene, const ScriptEntity& entity);

	// The Entity userdata at `index`, or null when the value is not an Entity.
	ScriptEntity* ToScriptEntity(lua_State* L, int index);

	int sol_lua_push(sol::types<LuaEntityRef>, lua_State* L, const LuaEntityRef& entity);
	int sol_lua_push(sol::types<LuaEntityList>, lua_State* L, const LuaEntityList& entities);

}
