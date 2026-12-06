#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Reflection/Value.h"
#include "Melaphyre/Scene/Entity.h"

#include <entt/entt.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace Melaphyre {

	struct ComponentInfo;
	struct FieldInfo;

	// Generic component access from Lua (Docs/Design/Scripting.md §13): one proxy userdata
	// (entity handle + component type) per GetComponent call, driven entirely by the reflection
	// registry, so components and methods registered by any module appear automatically. Fields are
	// camelCase; reads and writes go through FieldInfo::Get/Set; methods are MethodInfo::Invoke.

	// The component types scripts may use (not Hidden), with their index in ComponentRegistry.
	bool IsScriptableComponent(const ComponentInfo& component);

	// The ComponentRegistry index of the scriptable component `name`; raises a Lua error with a
	// suggestion for unknown names.
	uint32_t RequireComponentType(lua_State* L, std::string_view name);

	// Pushes a new proxy for component `typeIndex` of `entity` (inside a protected call).
	void PushComponentProxy(lua_State* L, entt::entity entity, uint32_t typeIndex);

	// Pops the function on the top of the stack into the members of component `component`'s proxies
	// (LuaApiBinder::ComponentMethod: Lua-only component methods). Call after
	// RegisterComponentBindings.
	void SetComponentMethod(lua_State* L, std::string_view component, std::string_view name);

	// The live entity of the proxy of component `component` at `index` (the `self` of a Lua-only
	// component method); raises for other values, destroyed entities and removed components.
	Entity ResolveComponentProxy(lua_State* L, int index, std::string_view component, std::string_view what);

	// Reflection's PascalCase field name as a Lua property name (.NET camelCase acronym rule):
	// Intensity -> intensity, FieldOfView -> fieldOfView, SSAOEnabled -> ssaoEnabled, ID -> id.
	std::string ToLuaFieldName(std::string_view name);

	// The LuaLS annotation type of a reflected value type ("number", "Vec3", "\"Point\"|\"Spot\"",
	// "Material|nil" for material references).
	std::string LuaTypeOfField(ValueType type, ValueType elementType, AssetType assetFilter, const std::vector<std::string>* enumNames);
	// The same for a field; arrays of records with known keys become table types
	// ("{ Time: number, Value: number }[]").
	std::string LuaTypeOfField(const FieldInfo& field);

}
