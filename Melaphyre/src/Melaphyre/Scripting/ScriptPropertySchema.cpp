#include "mppch.h"
#include "ScriptPropertySchema.h"

#include <charconv>

namespace Melaphyre {

	namespace {

		std::string TypeLabel(ValueType type, AssetType assetFilter)
		{
			if (type == ValueType::Asset && assetFilter != AssetType::None)
				return std::string(AssetTypeToString(assetFilter));
			return std::string(ValueTypeToString(type));
		}

		Error Mismatch(const ScriptPropertyInfo& property, const Value& stored)
		{
			return Error("property '{}' is a {} in the scene but {} in the script", property.Name, ValueTypeToString(stored.GetType()), TypeLabel(property.Type, property.AssetFilter));
		}

		std::optional<uint64_t> ParseDecimalID(std::string_view text)
		{
			uint64_t id = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
			if (text.empty() || error != std::errc() || end != text.data() + text.size())
				return std::nullopt;
			return id;
		}

		Result<Value> Coerce(const ScriptPropertyInfo& property, ValueType type, const Value& stored)
		{
			const ValueType storedType = stored.GetType();
			switch (type)
			{
				case ValueType::Bool:
					if (storedType == ValueType::Bool)
						return stored;
					break;
				case ValueType::Int:
					if (stored.IsNumber())
					{
						Result<int64_t> integer = stored.ToInt();
						if (integer.IsOk())
							return Value::Int(*integer);
					}
					break;
				case ValueType::Float:
					if (stored.IsNumber())
						return Value::Float(stored.ToFloat().ValueOr(0.0));
					break;
				case ValueType::String:
					if (storedType == ValueType::String)
						return stored;
					break;
				case ValueType::Vec2:
					if (storedType == ValueType::Vec2 || storedType == ValueType::Array)
					{
						if (Result<glm::vec2> vector = stored.ToVec2(); vector.IsOk())
							return Value::Vec2(*vector);
					}
					break;
				case ValueType::Vec3:
					if (storedType == ValueType::Vec3 || storedType == ValueType::Array)
					{
						if (Result<glm::vec3> vector = stored.ToVec3(); vector.IsOk())
							return Value::Vec3(*vector);
					}
					break;
				case ValueType::Vec4:
					if (storedType == ValueType::Vec4 || storedType == ValueType::Array)
					{
						if (Result<glm::vec4> vector = stored.ToVec4(); vector.IsOk())
							return Value::Vec4(*vector);
					}
					break;
				case ValueType::Quat:
					if (storedType == ValueType::Quat || storedType == ValueType::Vec3 || storedType == ValueType::Array)
					{
						if (Result<glm::quat> rotation = stored.ToQuat(); rotation.IsOk())
							return Value::Quat(*rotation);
					}
					break;
				case ValueType::Color3:
					if (storedType == ValueType::Color3 || storedType == ValueType::Vec3)
						return Value::Color3(stored.GetVec3());
					if (storedType == ValueType::Color4 || storedType == ValueType::Vec4)
						return Value::Color3(glm::vec3(stored.GetVec4()));
					if (storedType == ValueType::Array)
					{
						if (Result<glm::vec3> color = stored.ToVec3(); color.IsOk())
							return Value::Color3(*color);
					}
					break;
				case ValueType::Color4:
					if (storedType == ValueType::Color4 || storedType == ValueType::Vec4)
						return Value::Color4(stored.GetVec4());
					if (storedType == ValueType::Color3 || storedType == ValueType::Vec3)
						return Value::Color4(glm::vec4(stored.GetVec3(), 1.0f));
					if (storedType == ValueType::Array)
					{
						if (stored.GetArray().size() == 3)
						{
							if (Result<glm::vec3> color = stored.ToVec3(); color.IsOk())
								return Value::Color4(glm::vec4(*color, 1.0f));
						}
						else if (Result<glm::vec4> color = stored.ToVec4(); color.IsOk())
							return Value::Color4(*color);
					}
					break;
				case ValueType::Enum:
				{
					std::optional<int64_t> index;
					if (storedType == ValueType::Enum)
						index = stored.GetEnum();
					else if (storedType == ValueType::Int)
						index = stored.GetInt();
					else if (storedType == ValueType::String)
					{
						const auto& names = property.EnumNames;
						auto it = std::find(names.begin(), names.end(), stored.GetString());
						if (it == names.end())
							return Error("property '{}': '{}' is not one of its values", property.Name, stored.GetString());
						index = static_cast<int64_t>(it - names.begin());
					}
					if (!index)
						break;
					if (*index < 0 || *index >= static_cast<int64_t>(property.EnumNames.size()))
						return Error("property '{}': {} is not a valid value index (0 to {})", property.Name, *index, static_cast<int64_t>(property.EnumNames.size()) - 1);
					return Value::Enum(*index);
				}
				case ValueType::Entity:
					if (storedType == ValueType::Entity)
						return stored;
					if (storedType == ValueType::None)
						return Value::Entity(0);
					if (storedType == ValueType::Int && stored.GetInt() >= 0)
						return Value::Entity(static_cast<uint64_t>(stored.GetInt()));
					if (storedType == ValueType::String)
					{
						if (std::optional<uint64_t> id = ParseDecimalID(stored.GetString()))
							return Value::Entity(*id);
						return Error("property '{}': '{}' is not an entity ID", property.Name, stored.GetString());
					}
					break;
				case ValueType::Asset:
					if (storedType == ValueType::Asset)
					{
						const AssetReference& asset = stored.GetAsset();
						if (property.AssetFilter != AssetType::None && asset.Type != AssetType::None && asset.Type != property.AssetFilter && asset.Handle != 0)
							return Error("property '{}' expects a {} asset, the scene holds a {}", property.Name, AssetTypeToString(property.AssetFilter), AssetTypeToString(asset.Type));
						return Value::Asset(asset.Handle, property.AssetFilter != AssetType::None ? property.AssetFilter : asset.Type);
					}
					if (storedType == ValueType::None)
						return Value::Asset(0, property.AssetFilter);
					if (storedType == ValueType::Int && stored.GetInt() >= 0)
						return Value::Asset(static_cast<uint64_t>(stored.GetInt()), property.AssetFilter);
					if (storedType == ValueType::String)
					{
						if (std::optional<uint64_t> handle = ParseDecimalID(stored.GetString()))
							return Value::Asset(*handle, property.AssetFilter);
					}
					break;
				case ValueType::Array:
				{
					if (storedType != ValueType::Array)
						break;
					ScriptPropertyInfo element = property;
					element.Type = property.ElementType;
					ValueArray elements;
					elements.reserve(stored.GetArray().size());
					for (size_t i = 0; i < stored.GetArray().size(); i++)
					{
						Result<Value> converted = Coerce(element, property.ElementType, stored.GetArray()[i]);
						if (converted.IsError())
							return Error("property '{}' element {}: {}", property.Name, i + 1, converted.GetError());
						elements.push_back(std::move(converted).GetValue());
					}
					return Value::Array(std::move(elements));
				}
				default:
					break;
			}
			return Mismatch(property, stored);
		}

	}

	FieldInfo ScriptPropertyInfo::ToFieldInfo() const
	{
		FieldInfo field;
		field.Name = Name;
		field.DisplayName = DisplayName;
		field.Type = Type;
		field.ElementType = ElementType;
		field.AssetFilter = AssetFilter;
		field.EnumNames = EnumNames;
		field.Min = Min;
		field.Max = Max;
		field.Step = Step.value_or(0.0);
		field.Tooltip = Tooltip;
		if (Hidden)
			field.Flags |= static_cast<uint32_t>(FieldFlags::Hidden);
		if (ReadOnly)
			field.Flags |= static_cast<uint32_t>(FieldFlags::ReadOnly);
		return field;
	}

	const ScriptPropertyInfo* ScriptPropertySchema::Find(std::string_view name) const
	{
		for (const ScriptPropertyInfo& property : Properties)
		{
			if (property.Name == name)
				return &property;
		}
		return nullptr;
	}

	Result<Value> ScriptPropertySchema::CoerceOverride(const ScriptPropertyInfo& property, const Value& stored)
	{
		Result<Value> value = Coerce(property, property.Type, stored);
		if (value.IsError())
			return value;
		// Numbers respect the declared range, like reflected fields.
		if (value->GetType() == ValueType::Int || value->GetType() == ValueType::Float)
		{
			const double number = value->ToFloat().ValueOr(0.0);
			if (!std::isfinite(number))
				return Error("property '{}': {} is not a finite number", property.Name, number);
			// Min and Max may each be missing (std::clamp needs both bounds).
			double clamped = number;
			if (property.Min && clamped < *property.Min)
				clamped = *property.Min;
			if (property.Max && clamped > *property.Max)
				clamped = *property.Max;
			if (clamped != number)
				return value->GetType() == ValueType::Int ? Value::Int(static_cast<int64_t>(clamped)) : Value::Float(clamped);
		}
		return value;
	}

	Result<void> ScriptPropertySchema::ApplyOverride(Value& properties, std::string_view name, const Value& value) const
	{
		if (properties.GetType() != ValueType::Map)
			return Error("script properties must be a map");
		const ScriptPropertyInfo* property = Find(name);
		if (!property)
			return Error("the script declares no property '{}'", name);
		if (property->ReadOnly)
			return Error("property '{}' is read-only", name);
		Result<Value> converted = CoerceOverride(*property, value);
		if (converted.IsError())
			return Error(converted.GetError());
		properties.Set(std::string(name), std::move(converted).GetValue());
		return {};
	}

	std::string ScriptPropertyDisplayName(std::string_view name)
	{
		std::string result;
		result.reserve(name.size() + 4);
		for (size_t i = 0; i < name.size(); i++)
		{
			char character = name[i];
			if (character == '_')
			{
				if (!result.empty() && result.back() != ' ')
					result.push_back(' ');
				continue;
			}
			const bool upper = character >= 'A' && character <= 'Z';
			const bool previousLower = i > 0 && ((name[i - 1] >= 'a' && name[i - 1] <= 'z') || (name[i - 1] >= '0' && name[i - 1] <= '9'));
			if (upper && previousLower && !result.empty() && result.back() != ' ')
				result.push_back(' ');
			if ((result.empty() || result.back() == ' ') && character >= 'a' && character <= 'z')
				character = static_cast<char>(character - 'a' + 'A');
			result.push_back(character);
		}
		return result;
	}

}
