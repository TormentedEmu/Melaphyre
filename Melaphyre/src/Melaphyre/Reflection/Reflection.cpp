#include "mppch.h"
#include "Reflection.h"

#include <charconv>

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

}
