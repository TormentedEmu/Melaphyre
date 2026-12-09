#include "mppch.h"
#include "Reflection.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace Melaphyre {

	namespace {

		struct RegistryData
		{
			std::vector<std::unique_ptr<ComponentInfo>> Infos;
			std::vector<const ComponentInfo*> All;
			// Transparent hashing: lookups by std::string_view do not allocate.
			struct NameHash
			{
				using is_transparent = void;
				size_t operator()(std::string_view name) const { return std::hash<std::string_view>()(name); }
			};
			std::unordered_map<std::string, const ComponentInfo*, NameHash, std::equal_to<>> ByName;
			std::unordered_map<entt::id_type, const ComponentInfo*> ByType;
		};

		RegistryData& GetRegistry()
		{
			static RegistryData s_Registry;
			return s_Registry;
		}

		// Gives a raw getter result the field's declared type: Vec3 -> Color3, Entity -> Asset, ...
		Value Retag(Value value, const FieldInfo& field)
		{
			switch (field.Type)
			{
				case ValueType::Color3:
					if (value.GetType() == ValueType::Vec3)
						return Value::Color3(value.GetVec3());
					break;
				case ValueType::Color4:
					if (value.GetType() == ValueType::Vec4)
						return Value::Color4(value.GetVec4());
					break;
				case ValueType::Asset:
					if (value.GetType() == ValueType::Entity)
						return Value::Asset(value.GetEntity(), field.AssetFilter);
					break;
				case ValueType::Enum:
					if (value.GetType() == ValueType::Int)
						return Value::Enum(value.GetInt());
					break;
				default:
					break;
			}
			return value;
		}

		// A vector with every component clamped to the field's range (non-finite components are errors).
		Result<Value> ClampVector(const Value& value, const FieldInfo& field)
		{
			int size = 4;
			glm::vec4 clamped(0.0f);
			if (field.Type == ValueType::Vec2)
			{
				Result<glm::vec2> vector = value.ToVec2();
				if (vector.IsError())
					return Error(vector.GetError());
				clamped = glm::vec4(*vector, 0.0f, 0.0f);
				size = 2;
			}
			else if (field.Type == ValueType::Vec3)
			{
				Result<glm::vec3> vector = value.ToVec3();
				if (vector.IsError())
					return Error(vector.GetError());
				clamped = glm::vec4(*vector, 0.0f);
				size = 3;
			}
			else
			{
				Result<glm::vec4> vector = value.ToVec4();
				if (vector.IsError())
					return Error(vector.GetError());
				clamped = *vector;
			}
			for (int i = 0; i < size; i++)
			{
				if (!std::isfinite(clamped[i]))
					return Error("component {} is not a finite number", i);
				if (field.Min)
					clamped[i] = std::max(clamped[i], static_cast<float>(*field.Min));
				if (field.Max)
					clamped[i] = std::min(clamped[i], static_cast<float>(*field.Max));
			}
			if (size == 2)
				return Value::Vec2(glm::vec2(clamped));
			if (size == 3)
				return Value::Vec3(glm::vec3(clamped));
			return Value::Vec4(clamped);
		}

		// Brings an incoming value into the shape the raw setter expects: enum names become
		// indices, numbers are clamped to the field's range, asset and entity references become
		// plain IDs.
		Result<Value> Normalize(const Value& value, const FieldInfo& field)
		{
			switch (field.Type)
			{
				case ValueType::Enum:
				{
					if (value.GetType() == ValueType::String)
					{
						const std::string& name = value.GetString();
						for (size_t i = 0; i < field.EnumNames.size(); i++)
						{
							if (field.EnumNames[i] == name)
								return Value::Enum(static_cast<int64_t>(i));
						}
						return Error("'{}' is not one of the allowed values", name);
					}
					Result<int64_t> index = value.ToInt();
					if (index.IsError())
						return Error(index.GetError());
					if (!field.EnumNames.empty() && (*index < 0 || *index >= static_cast<int64_t>(field.EnumNames.size())))
						return Error("{} is not a valid value (0 to {})", *index, field.EnumNames.size() - 1);
					return Value::Enum(*index);
				}
				case ValueType::Int:
				{
					Result<int64_t> integer = value.ToInt();
					if (integer.IsError())
						return Error(integer.GetError());
					int64_t clamped = *integer;
					if (field.Min)
						clamped = std::max(clamped, static_cast<int64_t>(std::ceil(*field.Min)));
					if (field.Max)
						clamped = std::min(clamped, static_cast<int64_t>(std::floor(*field.Max)));
					return Value::Int(clamped);
				}
				case ValueType::Float:
				{
					Result<double> number = value.ToFloat();
					if (number.IsError())
						return Error(number.GetError());
					if (!std::isfinite(*number))
						return Error("{} is not a finite number", *number);
					double clamped = *number;
					if (field.Min)
						clamped = std::max(clamped, *field.Min);
					if (field.Max)
						clamped = std::min(clamped, *field.Max);
					return Value::Float(clamped);
				}
				case ValueType::Vec2:
				case ValueType::Vec3:
				case ValueType::Vec4:
					if (field.Min || field.Max)
						return ClampVector(value, field);
					return value;
				case ValueType::Asset:
				{
					if (value.GetType() == ValueType::Asset)
					{
						const AssetReference& reference = value.GetAsset();
						if (field.AssetFilter != AssetType::None && reference.Type != AssetType::None && reference.Type != field.AssetFilter && reference.Handle != 0)
							return Error("expected a {} asset, got a {}", AssetTypeToString(field.AssetFilter), AssetTypeToString(reference.Type));
						return Value::Entity(reference.Handle);
					}
					return value;
				}
				default:
					return value;
			}
		}

	}

	std::string_view FieldPresentationToString(FieldPresentation presentation)
	{
		switch (presentation)
		{
			case FieldPresentation::Default: return "Default";
			case FieldPresentation::GroupToggle: return "GroupToggle";
			case FieldPresentation::RandomRange: return "RandomRange";
			case FieldPresentation::Curve: return "Curve";
			case FieldPresentation::Gradient: return "Gradient";
			case FieldPresentation::AxisToggles: return "AxisToggles";
		}
		return "Default";
	}

	Value FieldInfo::Get(const void* component) const
	{
		MP_CORE_ASSERT(Getter, "Field '{}' has no getter", Name);
		return Retag(Getter(component), *this);
	}

	Result<void> FieldInfo::Set(void* component, const Value& value) const
	{
		MP_CORE_ASSERT(Setter, "Field '{}' has no setter", Name);
		Result<Value> normalized = Normalize(value, *this);
		if (normalized.IsError())
			return Error("{}: {}", Name, normalized.GetError());
		Result<void> stored = Setter(component, *normalized);
		if (stored.IsError())
			return Error("{}: {}", Name, stored.GetError());
		return {};
	}

	const FieldInfo* ComponentInfo::FindField(std::string_view name) const
	{
		for (const FieldInfo& field : Fields)
		{
			if (field.Name == name)
				return &field;
		}
		return nullptr;
	}

	const MethodInfo* ComponentInfo::FindMethod(std::string_view name) const
	{
		for (const MethodInfo& method : Methods)
		{
			if (method.Name == name)
				return &method;
		}
		return nullptr;
	}

	Value ComponentInfo::ToValue(const void* component) const
	{
		Value map = Value::Map();
		if (!component)
			return map;
		for (const FieldInfo& field : Fields)
		{
			if (field.IsSerialized())
				map.Set(field.Name, field.Get(component));
		}
		return map;
	}

	Result<void> ComponentInfo::ApplyValue(void* component, const Value& map, bool ignoreUnknown, std::vector<std::string>* warnings) const
	{
		if (map.GetType() != ValueType::Map)
			return Error("{}: expected a map of fields, got {}", Name, ValueTypeToString(map.GetType()));
		if (!component)
			return map.GetMap().empty() ? Result<void>() : Error("{} has no fields", Name);

		for (const auto& [key, value] : map.GetMap())
		{
			const FieldInfo* field = FindField(key);
			if (!field || !field->IsSerialized())
			{
				if (!ignoreUnknown)
					return Error("{} has no field '{}'", Name, key);
				if (warnings)
					warnings->push_back(fmt::format("{} has no field '{}'; it was ignored", Name, key));
				continue;
			}
			if (Result<void> set = field->Set(component, value); set.IsError())
				return Error("{}.{}", Name, set.GetError());
		}
		return {};
	}

	ComponentInfo& ComponentRegistry::Register(ComponentInfo info)
	{
		RegistryData& registry = GetRegistry();
		MP_CORE_ASSERT(!registry.ByName.contains(info.Name), "Component '{}' is registered twice", info.Name);
		MP_CORE_ASSERT(!registry.ByType.contains(info.TypeID), "Component type of '{}' is registered twice", info.Name);

		ComponentInfo& stored = *registry.Infos.emplace_back(std::make_unique<ComponentInfo>(std::move(info)));
		registry.All.push_back(&stored);
		registry.ByName.emplace(stored.Name, &stored);
		registry.ByType.emplace(stored.TypeID, &stored);
		return stored;
	}

	bool ComponentRegistry::AddMethod(entt::id_type typeID, MethodInfo method)
	{
		MP_CORE_ASSERT(method.Invoke, "Method '{}' has no implementation", method.Name);
		for (const std::unique_ptr<ComponentInfo>& info : GetRegistry().Infos)
		{
			if (info->TypeID != typeID)
				continue;
			std::erase_if(info->Methods, [&method](const MethodInfo& existing) { return existing.Name == method.Name; });
			info->Methods.push_back(std::move(method));
			return true;
		}
		return false;
	}

	void ComponentRegistry::Clear()
	{
		RegistryData& registry = GetRegistry();
		registry.ByName.clear();
		registry.ByType.clear();
		registry.All.clear();
		registry.Infos.clear();
	}

	const ComponentInfo* ComponentRegistry::Find(std::string_view name)
	{
		const RegistryData& registry = GetRegistry();
		auto it = registry.ByName.find(name);
		return it != registry.ByName.end() ? it->second : nullptr;
	}

	const ComponentInfo* ComponentRegistry::Find(entt::id_type typeID)
	{
		const RegistryData& registry = GetRegistry();
		auto it = registry.ByType.find(typeID);
		return it != registry.ByType.end() ? it->second : nullptr;
	}

	const std::vector<const ComponentInfo*>& ComponentRegistry::GetAll()
	{
		return GetRegistry().All;
	}

	namespace Reflection {

		Result<UUID> FieldTraits<UUID>::FromValue(const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::Entity: return value.GetEntity();
				case ValueType::Asset: return value.GetAsset().Handle;
				case ValueType::Int:
				{
					// IDs above INT64_MAX travel as negative Int values (two's complement).
					return UUID(static_cast<uint64_t>(value.GetInt()));
				}
				case ValueType::String:
				{
					uint64_t number = 0;
					const std::string& text = value.GetString();
					const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
					if (error == std::errc() && end == text.data() + text.size() && !text.empty())
						return UUID(number);
					return Error("'{}' is not an ID", text);
				}
				default: return Error("expected an ID, got {}", ValueTypeToString(value.GetType()));
			}
		}

		Result<RecordReader> RecordReader::Open(const Value& value, std::initializer_list<std::string_view> keys)
		{
			if (value.GetType() != ValueType::Map)
				return Error("expected a record (a map), got {}", ValueTypeToString(value.GetType()));
			for (const auto& [key, element] : value.GetMap())
			{
				if (std::find(keys.begin(), keys.end(), std::string_view(key)) == keys.end())
					return Error("unknown key '{}'", key);
			}
			return RecordReader(value.GetMap());
		}

		bool RecordReader::Has(std::string_view key) const
		{
			return std::any_of(m_Map->begin(), m_Map->end(), [key](const auto& entry) { return entry.first == key; });
		}

		Result<float> RecordReader::ReadFloat(std::string_view key) const
		{
			if (!Has(key))
				return Error("missing '{}'", key);
			return ReadFloat(key, 0.0f);
		}

		Result<float> RecordReader::ReadFloat(std::string_view key, float fallback) const
		{
			for (const auto& [name, element] : *m_Map)
			{
				if (name != key)
					continue;
				Result<float> number = FieldTraits<float>::FromValue(element);
				if (number.IsError())
					return Error("{}: {}", key, number.GetError());
				return *number;
			}
			return fallback;
		}

		Result<int64_t> RecordReader::ReadInt(std::string_view key, int64_t fallback) const
		{
			for (const auto& [name, element] : *m_Map)
			{
				if (name != key)
					continue;
				Result<int64_t> number = element.ToInt();
				if (number.IsError())
					return Error("{}: {}", key, number.GetError());
				return *number;
			}
			return fallback;
		}

		Result<glm::vec4> RecordReader::ReadColor(std::string_view key) const
		{
			for (const auto& [name, element] : *m_Map)
			{
				if (name != key)
					continue;
				const bool rgb = element.GetType() == ValueType::Color3 || element.GetType() == ValueType::Vec3 || (element.GetType() == ValueType::Array && element.GetArray().size() == 3);
				if (rgb)
				{
					Result<glm::vec3> color = RequireFinite(element.ToVec3());
					if (color.IsError())
						return Error("{}: {}", key, color.GetError());
					return glm::vec4(*color, 1.0f);
				}
				Result<glm::vec4> color = RequireFinite(element.ToVec4());
				if (color.IsError())
					return Error("{}: {}", key, color.GetError());
				return *color;
			}
			return Error("missing '{}'", key);
		}

		Value FieldTraits<Curve>::ToValue(const Curve& curve)
		{
			ValueArray keys;
			keys.reserve(curve.GetKeys().size());
			for (const CurveKey& key : curve.GetKeys())
				keys.push_back(Value::Map({ { "Time", Value::Float(key.Time) }, { "Value", Value::Float(key.Value) } }));
			return Value::Array(std::move(keys));
		}

		Result<Curve> FieldTraits<Curve>::FromValue(const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of {{ Time, Value }} keys, got {}", ValueTypeToString(value.GetType()));
			const ValueArray& elements = value.GetArray();
			if (elements.size() > Curve::MaxKeys)
				return Error("a curve has at most {} keys (got {})", Curve::MaxKeys, elements.size());
			std::vector<CurveKey> keys;
			keys.reserve(elements.size());
			for (size_t i = 0; i < elements.size(); i++)
			{
				Result<RecordReader> record = RecordReader::Open(elements[i], { "Time", "Value" });
				if (record.IsError())
					return Error("key {}: {}", i, record.GetError());
				Result<float> time = record->ReadFloat("Time");
				if (time.IsError())
					return Error("key {}: {}", i, time.GetError());
				Result<float> number = record->ReadFloat("Value");
				if (number.IsError())
					return Error("key {}: {}", i, number.GetError());
				keys.push_back({ *time, *number });
			}
			Curve curve;
			if (Result<void> set = curve.SetKeys(std::move(keys)); set.IsError())
				return Error(set.GetError());
			return curve;
		}

		void FieldTraits<Curve>::Describe(FieldInfo& field)
		{
			field.ElementType = ValueType::Map;
			field.Presentation = FieldPresentation::Curve;
			field.ElementFields.clear();
			FieldInfo& time = field.ElementFields.emplace_back();
			time.Name = "Time";
			time.DisplayName = "Time";
			time.Type = ValueType::Float;
			time.Min = 0.0;
			time.Max = 1.0;
			time.Tooltip = "Normalized time (0 = start, 1 = end)";
			FieldInfo& number = field.ElementFields.emplace_back();
			number.Name = "Value";
			number.DisplayName = "Value";
			number.Type = ValueType::Float;
		}

		Value FieldTraits<Gradient>::ToValue(const Gradient& gradient)
		{
			ValueArray keys;
			keys.reserve(gradient.GetKeys().size());
			for (const GradientKey& key : gradient.GetKeys())
				keys.push_back(Value::Map({ { "Time", Value::Float(key.Time) }, { "Color", Value::Color4(key.Color) } }));
			return Value::Array(std::move(keys));
		}

		Result<Gradient> FieldTraits<Gradient>::FromValue(const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of {{ Time, Color }} keys, got {}", ValueTypeToString(value.GetType()));
			const ValueArray& elements = value.GetArray();
			if (elements.size() > Gradient::MaxKeys)
				return Error("a gradient has at most {} keys (got {})", Gradient::MaxKeys, elements.size());
			std::vector<GradientKey> keys;
			keys.reserve(elements.size());
			for (size_t i = 0; i < elements.size(); i++)
			{
				Result<RecordReader> record = RecordReader::Open(elements[i], { "Time", "Color" });
				if (record.IsError())
					return Error("key {}: {}", i, record.GetError());
				Result<float> time = record->ReadFloat("Time");
				if (time.IsError())
					return Error("key {}: {}", i, time.GetError());
				Result<glm::vec4> color = record->ReadColor("Color");
				if (color.IsError())
					return Error("key {}: {}", i, color.GetError());
				keys.push_back({ *time, *color });
			}
			Gradient gradient;
			if (Result<void> set = gradient.SetKeys(std::move(keys)); set.IsError())
				return Error(set.GetError());
			return gradient;
		}

		void FieldTraits<Gradient>::Describe(FieldInfo& field)
		{
			field.ElementType = ValueType::Map;
			field.Presentation = FieldPresentation::Gradient;
			field.ElementFields.clear();
			FieldInfo& time = field.ElementFields.emplace_back();
			time.Name = "Time";
			time.DisplayName = "Time";
			time.Type = ValueType::Float;
			time.Min = 0.0;
			time.Max = 1.0;
			time.Tooltip = "Normalized time (0 = start, 1 = end)";
			FieldInfo& color = field.ElementFields.emplace_back();
			color.Name = "Color";
			color.DisplayName = "Color";
			color.Type = ValueType::Color4;
		}

		void FieldTraits<glm::bvec3>::Describe(FieldInfo& field)
		{
			field.ElementType = ValueType::Bool;
			field.Presentation = FieldPresentation::AxisToggles;
		}

		Result<glm::bvec3> FieldTraits<glm::bvec3>::FromValue(const Value& value)
		{
			if (value.GetType() != ValueType::Array || value.GetArray().size() != 3)
				return Error("expected three booleans [x, y, z]");
			glm::bvec3 result(false);
			for (int i = 0; i < 3; i++)
			{
				Result<bool> component = value.GetArray()[i].ToBool();
				if (component.IsError())
					return Error("element {}: {}", i, component.GetError());
				result[i] = *component;
			}
			return result;
		}

	}

	FieldBuilder& FieldBuilder::DisplayName(std::string name)
	{
		m_Field.DisplayName = std::move(name);
		return *this;
	}

	FieldBuilder& FieldBuilder::Tooltip(std::string text)
	{
		m_Field.Tooltip = std::move(text);
		return *this;
	}

	FieldBuilder& FieldBuilder::Range(double min, double max)
	{
		MP_CORE_ASSERT(min <= max, "Field '{}': invalid range", m_Field.Name);
		m_Field.Min = min;
		m_Field.Max = max;
		return *this;
	}

	FieldBuilder& FieldBuilder::Min(double min)
	{
		m_Field.Min = min;
		return *this;
	}

	FieldBuilder& FieldBuilder::Step(double step)
	{
		m_Field.Step = step;
		return *this;
	}

	FieldBuilder& FieldBuilder::Enum(std::vector<std::string> names)
	{
		MP_CORE_ASSERT(m_Field.Type == ValueType::Enum, "Field '{}' is not an enum", m_Field.Name);
		m_Field.EnumNames = std::move(names);
		return *this;
	}

	FieldBuilder& FieldBuilder::Color()
	{
		MP_CORE_ASSERT(m_Field.Type == ValueType::Vec3 || m_Field.Type == ValueType::Vec4, "Field '{}' cannot be a color", m_Field.Name);
		m_Field.Type = m_Field.Type == ValueType::Vec3 ? ValueType::Color3 : ValueType::Color4;
		return *this;
	}

	FieldBuilder& FieldBuilder::Entity()
	{
		MP_CORE_ASSERT(m_Field.Type == ValueType::Entity || m_Field.Type == ValueType::Array, "Field '{}' cannot reference entities", m_Field.Name);
		if (m_Field.Type == ValueType::Array)
			m_Field.ElementType = ValueType::Entity;
		return *this;
	}

	FieldBuilder& FieldBuilder::Asset(AssetType type)
	{
		MP_CORE_ASSERT(m_Field.Type == ValueType::Entity || m_Field.Type == ValueType::Asset || m_Field.Type == ValueType::Array, "Field '{}' cannot reference assets", m_Field.Name);
		if (m_Field.Type == ValueType::Array)
			m_Field.ElementType = ValueType::Asset;
		else
			m_Field.Type = ValueType::Asset;
		m_Field.AssetFilter = type;
		return *this;
	}

	FieldBuilder& FieldBuilder::Hidden()
	{
		m_Field.Flags |= static_cast<uint32_t>(FieldFlags::Hidden);
		return *this;
	}

	FieldBuilder& FieldBuilder::ReadOnly()
	{
		m_Field.Flags |= static_cast<uint32_t>(FieldFlags::ReadOnly);
		return *this;
	}

	FieldBuilder& FieldBuilder::RuntimeOnly()
	{
		m_Field.Flags |= static_cast<uint32_t>(FieldFlags::RuntimeOnly);
		return *this;
	}

	FieldBuilder& FieldBuilder::Group(std::string group)
	{
		m_Field.Group = std::move(group);
		return *this;
	}

	FieldBuilder& FieldBuilder::GroupToggle()
	{
		MP_CORE_ASSERT(m_Field.Type == ValueType::Bool, "Field '{}' cannot toggle a group", m_Field.Name);
		m_Field.Presentation = FieldPresentation::GroupToggle;
		return *this;
	}

	FieldBuilder& FieldBuilder::RandomRange()
	{
		MP_CORE_ASSERT(m_Field.Type == ValueType::Vec2, "Field '{}' cannot be a random range", m_Field.Name);
		m_Field.Presentation = FieldPresentation::RandomRange;
		return *this;
	}

	FieldBuilder FieldBuilder::Element(std::string name, ValueType type)
	{
		MP_CORE_ASSERT(m_Field.Type == ValueType::Array, "Field '{}' has no elements", m_Field.Name);
		m_Field.ElementType = ValueType::Map;
		FieldInfo& element = m_Field.ElementFields.emplace_back();
		element.DisplayName = name;
		element.Name = std::move(name);
		element.Type = type;
		return FieldBuilder(element);
	}

}
