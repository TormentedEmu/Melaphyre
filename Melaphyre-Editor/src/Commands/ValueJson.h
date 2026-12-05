#pragma once

#include "Commands/CommandError.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Reflection/Value.h"
#include "Melaphyre/Scene/Entity.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	class CommandContext;

	// Reflected values on the wire (Docs/Design/RemoteControl.md §3.3): field names stay PascalCase;
	// entity ids are strings (null for none); assets are their text reference ("Assets/a.mat",
	// "Builtin/Cube") when known, else the handle string; enums are names; rotations are Euler
	// degrees; floats use their shortest text.
	class ValueJson
	{
	public:
		static Json ToWire(const Value& value, const FieldInfo* field = nullptr);
		// Every serialized field of a component (or only `fields`), in reflection order.
		static Json ComponentToWire(const ComponentInfo& component, const void* data, const std::vector<std::string>* fields = nullptr);
		// Every serialized component of an entity except the identity ones (ID, Relationship).
		static Json EntityComponentsToWire(Entity entity, const std::vector<const ComponentInfo*>* only = nullptr);

		// Converts a field value from the wire, resolving entity and asset references through the
		// context. Errors name the component and field.
		static Expected<Value> FieldFromWire(CommandContext& context, const ComponentInfo& component, const FieldInfo& field, const Json& json);

		using FieldValues = std::vector<std::pair<const FieldInfo*, Value>>;
		// Validates a { Field: value } object for a component: unknown fields (with suggestions),
		// read-only and hidden fields, and every value. Nothing is written.
		static Expected<FieldValues> ParseComponentValues(CommandContext& context, const ComponentInfo& component, const Json& values);
		// Writes validated values through Scene::SetComponentField, so running systems see each change;
		// errors (rare: setters may still refuse a value) name the field. A component added just now
		// passes `notifyChanges = false`: its systems learn about it from the "added" notification.
		static std::optional<CommandError> ApplyComponentValues(Entity entity, const ComponentInfo& component, const FieldValues& values, bool notifyChanges = true);

		// A registered component type by name ("Light"; "LightComponent" also works), else
		// ComponentTypeNotFound with suggestions. Hidden types (ID, Relationship, ...) are refused unless
		// `allowHidden`.
		static Expected<const ComponentInfo*> FindComponentType(std::string_view name, bool allowHidden = false);
		// { name, displayName, type, default, ... } of a field, for component.list.
		static Json DescribeField(const FieldInfo& field, const void* defaults);
	};

}
