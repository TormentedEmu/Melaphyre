#include "mppch.h"
#include "Value.h"

namespace Melaphyre {

	std::string_view ValueTypeToString(ValueType type)
	{
		switch (type)
		{
			case ValueType::None: return "None";
			case ValueType::Bool: return "Bool";
			case ValueType::Int: return "Int";
			case ValueType::Float: return "Float";
			case ValueType::String: return "String";
			case ValueType::Vec2: return "Vec2";
			case ValueType::Vec3: return "Vec3";
			case ValueType::Vec4: return "Vec4";
			case ValueType::Quat: return "Quat";
			case ValueType::Color3: return "Color3";
			case ValueType::Color4: return "Color4";
			case ValueType::Enum: return "Enum";
			case ValueType::Entity: return "Entity";
			case ValueType::Asset: return "Asset";
			case ValueType::Array: return "Array";
			case ValueType::Map: return "Map";
		}
		return "Unknown";
	}

	Value::Value(ValueType type, Storage storage)
		: m_Type(type), m_Storage(std::move(storage))
	{
	}

	Value Value::Bool(bool value)
	{
		return Value(ValueType::Bool, value);
	}
	Value Value::Int(int64_t value)
	{
		return Value(ValueType::Int, value);
	}
	Value Value::Float(double value)
	{
		return Value(ValueType::Float, value);
	}
	Value Value::String(std::string value)
	{
		return Value(ValueType::String, std::move(value));
	}
	Value Value::Vec2(const glm::vec2& value)
	{
		return Value(ValueType::Vec2, value);
	}
	Value Value::Vec3(const glm::vec3& value)
	{
		return Value(ValueType::Vec3, value);
	}
	Value Value::Vec4(const glm::vec4& value)
	{
		return Value(ValueType::Vec4, value);
	}
	Value Value::Quat(const glm::quat& value)
	{
		return Value(ValueType::Quat, value);
	}
	Value Value::Color3(const glm::vec3& value)
	{
		return Value(ValueType::Color3, value);
	}
	Value Value::Color4(const glm::vec4& value)
	{
		return Value(ValueType::Color4, value);
	}
	Value Value::Enum(int64_t index)
	{
		return Value(ValueType::Enum, EnumValue{ index });
	}
	Value Value::Entity(UUID id)
	{
		return Value(ValueType::Entity, EntityReference{ id });
	}
	Value Value::Asset(AssetHandle handle, AssetType type)
	{
		return Value(ValueType::Asset, AssetReference{ handle, type });
	}
	Value Value::Array(ValueArray elements)
	{
		return Value(ValueType::Array, std::move(elements));
	}
	Value Value::Map(ValueMap entries)
	{
		return Value(ValueType::Map, std::move(entries));
	}

#define MP_VALUE_CHECK(condition) MP_CORE_ASSERT(condition, "Value of type {} accessed as the wrong type", ValueTypeToString(m_Type))

	bool Value::GetBool() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Bool);
		return std::get<bool>(m_Storage);
	}

	int64_t Value::GetInt() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Int);
		return std::get<int64_t>(m_Storage);
	}

	double Value::GetFloat() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Float);
		return std::get<double>(m_Storage);
	}

	const std::string& Value::GetString() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::String);
		return std::get<std::string>(m_Storage);
	}

	glm::vec2 Value::GetVec2() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Vec2);
		return std::get<glm::vec2>(m_Storage);
	}

	glm::vec3 Value::GetVec3() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Vec3 || m_Type == ValueType::Color3);
		return std::get<glm::vec3>(m_Storage);
	}

	glm::vec4 Value::GetVec4() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Vec4 || m_Type == ValueType::Color4);
		return std::get<glm::vec4>(m_Storage);
	}

	glm::quat Value::GetQuat() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Quat);
		return std::get<glm::quat>(m_Storage);
	}

	int64_t Value::GetEnum() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Enum);
		return std::get<EnumValue>(m_Storage).Index;
	}

	UUID Value::GetEntity() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Entity);
		return std::get<EntityReference>(m_Storage).ID;
	}

	const AssetReference& Value::GetAsset() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Asset);
		return std::get<AssetReference>(m_Storage);
	}

	const ValueArray& Value::GetArray() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Array);
		return std::get<ValueArray>(m_Storage);
	}

	ValueArray& Value::GetArray()
	{
		MP_VALUE_CHECK(m_Type == ValueType::Array);
		return std::get<ValueArray>(m_Storage);
	}

	const ValueMap& Value::GetMap() const
	{
		MP_VALUE_CHECK(m_Type == ValueType::Map);
		return std::get<ValueMap>(m_Storage);
	}

	ValueMap& Value::GetMap()
	{
		MP_VALUE_CHECK(m_Type == ValueType::Map);
		return std::get<ValueMap>(m_Storage);
	}

#undef MP_VALUE_CHECK

	namespace {

		Error ConversionError(ValueType from, std::string_view to)
		{
			return Error("expected {}, got {}", to, ValueTypeToString(from));
		}

	}

	Result<bool> Value::ToBool() const
	{
		if (m_Type == ValueType::Bool)
			return std::get<bool>(m_Storage);
		return ConversionError(m_Type, "Bool");
	}

	Result<int64_t> Value::ToInt() const
	{
		switch (m_Type)
		{
			case ValueType::Int: return std::get<int64_t>(m_Storage);
			case ValueType::Enum: return std::get<EnumValue>(m_Storage).Index;
			case ValueType::Float:
			{
				const double value = std::get<double>(m_Storage);
				if (std::isfinite(value) && std::trunc(value) == value && value >= -9.2233720368547758e18 && value < 9.2233720368547758e18)
					return static_cast<int64_t>(value);
				return Error("expected a whole number, got {}", value);
			}
			default: return ConversionError(m_Type, "Int");
		}
	}

	Result<double> Value::ToFloat() const
	{
		if (m_Type == ValueType::Float)
			return std::get<double>(m_Storage);
		if (m_Type == ValueType::Int)
			return static_cast<double>(std::get<int64_t>(m_Storage));
		return ConversionError(m_Type, "Float");
	}

	Result<std::string> Value::ToString() const
	{
		if (m_Type == ValueType::String)
			return std::get<std::string>(m_Storage);
		return ConversionError(m_Type, "String");
	}

	namespace {

		// An Array of exactly N numbers, as JSON and YAML sequences arrive.
		template<int N>
		Result<glm::vec<N, float>> ArrayToVector(const ValueArray& array)
		{
			if (array.size() != N)
				return Error("expected {} numbers, got {}", N, array.size());
			glm::vec<N, float> result(0.0f);
			for (int i = 0; i < N; i++)
			{
				Result<double> component = array[i].ToFloat();
				if (component.IsError())
					return Error("element {}: {}", i, component.GetError());
				if (!std::isfinite(*component) || std::abs(*component) > static_cast<double>(std::numeric_limits<float>::max()))
					return Error("element {}: {} is not a finite number", i, *component);
				result[i] = static_cast<float>(*component);
			}
			return result;
		}

	}

	Result<glm::vec2> Value::ToVec2() const
	{
		if (m_Type == ValueType::Vec2)
			return std::get<glm::vec2>(m_Storage);
		if (m_Type == ValueType::Array)
			return ArrayToVector<2>(std::get<ValueArray>(m_Storage));
		return ConversionError(m_Type, "Vec2");
	}

	Result<glm::vec3> Value::ToVec3() const
	{
		if (m_Type == ValueType::Vec3 || m_Type == ValueType::Color3)
			return std::get<glm::vec3>(m_Storage);
		if (m_Type == ValueType::Array)
			return ArrayToVector<3>(std::get<ValueArray>(m_Storage));
		return ConversionError(m_Type, "Vec3");
	}

	Result<glm::vec4> Value::ToVec4() const
	{
		if (m_Type == ValueType::Vec4 || m_Type == ValueType::Color4)
			return std::get<glm::vec4>(m_Storage);
		if (m_Type == ValueType::Array)
			return ArrayToVector<4>(std::get<ValueArray>(m_Storage));
		return ConversionError(m_Type, "Vec4");
	}

	Result<glm::quat> Value::ToQuat() const
	{
		glm::quat rotation;
		if (m_Type == ValueType::Quat)
			rotation = std::get<glm::quat>(m_Storage);
		else if (m_Type == ValueType::Vec3)
			rotation = glm::quat(glm::radians(std::get<glm::vec3>(m_Storage)));
		else if (m_Type == ValueType::Vec4)
		{
			const glm::vec4 xyzw = std::get<glm::vec4>(m_Storage);
			rotation = glm::quat(xyzw.w, xyzw.x, xyzw.y, xyzw.z);
		}
		else if (m_Type == ValueType::Array && std::get<ValueArray>(m_Storage).size() == 3)
		{
			Result<glm::vec3> euler = ToVec3();
			if (euler.IsError())
				return Error(euler.GetError());
			rotation = glm::quat(glm::radians(*euler));
		}
		else if (m_Type == ValueType::Array && std::get<ValueArray>(m_Storage).size() == 4)
		{
			Result<glm::vec4> xyzw = ToVec4();
			if (xyzw.IsError())
				return Error(xyzw.GetError());
			rotation = glm::quat(xyzw->w, xyzw->x, xyzw->y, xyzw->z);
		}
		else
			return Error("expected a rotation (Quat, Euler degrees [x, y, z] or quaternion [x, y, z, w]), got {}", ValueTypeToString(m_Type));

		const float length = glm::length(rotation);
		if (!std::isfinite(length) || length < 1e-6f)
			return Error("the rotation is not a valid quaternion");
		return rotation / length;
	}

	const Value* Value::Find(std::string_view key) const
	{
		if (m_Type != ValueType::Map)
			return nullptr;
		for (const auto& [entryKey, value] : std::get<ValueMap>(m_Storage))
		{
			if (entryKey == key)
				return &value;
		}
		return nullptr;
	}

	Value* Value::Find(std::string_view key)
	{
		return const_cast<Value*>(std::as_const(*this).Find(key));
	}

	void Value::Set(std::string key, Value value)
	{
		MP_CORE_ASSERT(m_Type == ValueType::Map, "Value::Set on a {}", ValueTypeToString(m_Type));
		if (Value* existing = Find(key))
		{
			*existing = std::move(value);
			return;
		}
		std::get<ValueMap>(m_Storage).emplace_back(std::move(key), std::move(value));
	}

	bool Value::operator==(const Value& other) const
	{
		return m_Type == other.m_Type && m_Storage == other.m_Storage;
	}

}
