#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Reflection/Value.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// One property a behaviour declares in its Properties table (Docs/Design/Scripting.md §9). The
	// metadata matches FieldInfo so the inspector draws script properties like component fields.
	struct ScriptPropertyInfo
	{
		std::string Name;        // as written in the script (camelCase by convention)
		std::string DisplayName; // "Jump Impulse" unless displayName is given
		ValueType Type = ValueType::None;
		ValueType ElementType = ValueType::None; // Array
		AssetType AssetFilter = AssetType::None; // Asset and Asset arrays
		Value Default;
		std::optional<double> Min;
		std::optional<double> Max;
		std::optional<double> Step;
		std::string Tooltip;
		std::string Category;
		std::vector<std::string> EnumNames;
		bool Hidden = false;
		bool ReadOnly = false;
		int64_t Order = 0;

		// A FieldInfo with this metadata (no getter or setter) for generic inspector drawers.
		FieldInfo ToFieldInfo() const;
	};

	// The declared properties of a behaviour, sorted by (Order, Name): Lua tables keep no
	// declaration order, so the inspector order is explicit `order` values, then alphabetical.
	struct ScriptPropertySchema
	{
		std::vector<ScriptPropertyInfo> Properties;

		const ScriptPropertyInfo* Find(std::string_view name) const;

		// Converts a stored override (ScriptComponent.Scripts[i].Properties) to the declared type:
		// same type as is; Int <-> Float when exact; Color3 <-> Color4 (alpha dropped / 1); Enum
		// from an index, an Int or a name; Entity from an Entity reference, a non-negative Int or a
		// decimal String (IDs typed by hand or read without a schema); Asset from an Asset or an Int
		// handle; arrays element by element. Anything else is an error that names the property and
		// both types.
		static Result<Value> CoerceOverride(const ScriptPropertyInfo& property, const Value& stored);

		// Validates `value` for `name` and stores it in `properties` (a Map), the single path used by
		// the inspector, remote control and Entity:AddScript.
		Result<void> ApplyOverride(Value& properties, std::string_view name, const Value& value) const;
	};

	// "jumpImpulse" -> "Jump Impulse".
	std::string ScriptPropertyDisplayName(std::string_view name);

}
