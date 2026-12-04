#pragma once

#include "Melaphyre/Reflection/Value.h"

#include <entt/entt.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace Melaphyre {

	struct ComponentInfo;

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

	// Reflection's PascalCase field name as a Lua property name (.NET camelCase acronym rule):
	// Intensity -> intensity, FieldOfView -> fieldOfView, SSAOEnabled -> ssaoEnabled, ID -> id.
	std::string ToLuaFieldName(std::string_view name);

	// The LuaLS annotation type of a reflected value type ("number", "Vec3", "\"Point\"|\"Spot\"").
	std::string LuaTypeOfField(ValueType type, ValueType elementType, const std::vector<std::string>* enumNames);

}
