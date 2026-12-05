#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/Value.h"

#include <string>
#include <vector>

struct lua_State;

namespace Melaphyre {

	struct FieldInfo;
	struct ScriptPropertyInfo;

	// What a conversion expects (a field or property type). None infers the type from the value.
	struct LuaValueType
	{
		ValueType Type = ValueType::None;
		ValueType ElementType = ValueType::None;  // Array
		AssetType AssetFilter = AssetType::None;  // Asset
		const std::vector<std::string>* EnumNames = nullptr;

		static LuaValueType Of(const FieldInfo& field);
		static LuaValueType Of(const ScriptPropertyInfo& property);
	};

	// Conversions between reflection Values and Lua values (Docs/Design/Scripting.md §10):
	// numbers, strings, math userdata (copies), Color for Color3/Color4, enum names, interned
	// entities (nil when missing), Asset userdata, arrays as sequences and maps as tables.
	class LuaValue
	{
	public:
		// Pushes `value` (inside a protected call: it allocates, and values nested deeper than the
		// conversion limit raise a Lua error).
		static void Push(lua_State* L, const Value& value, const LuaValueType& type = {});

		// Converts the Lua value at `index`. Raw access only (no metamethods), so it is safe on
		// script-provided tables; errors describe the mismatch ("expected Vec3, got number").
		// Nesting is limited and Lua stack space is reserved per level, so deep tables are errors.
		static Result<Value> ToValue(lua_State* L, int index, const LuaValueType& type = {});
	private:
		static void PushNested(lua_State* L, const Value& value, const LuaValueType& type, int depth);
	};

}
