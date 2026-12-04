#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Melaphyre {

	enum class ValueType : uint8_t
	{
		None = 0,
		Bool,
		Int,
		Float,
		String,
		Vec2,
		Vec3,
		Vec4,
		Quat,
		Color3,
		Color4,
		Enum,
		Entity,
		Asset,
		Array,
		Map
	};

	std::string_view ValueTypeToString(ValueType type);

	class Value;

	struct EnumValue
	{
		int64_t Index = 0;
		bool operator==(const EnumValue&) const = default;
	};

	struct EntityReference
	{
		UUID ID = 0;
		bool operator==(const EntityReference&) const = default;
	};

	struct AssetReference
	{
		AssetHandle Handle = 0;
		AssetType Type = AssetType::None;
		bool operator==(const AssetReference&) const = default;
	};

	using ValueArray = std::vector<Value>;
	// Ordered map: keys keep their insertion order so serialization is stable.
	using ValueMap = std::vector<std::pair<std::string, Value>>;

	// A dynamically typed value: what reflection, serialization, remote control and scripting
	// exchange (Docs/Architecture.md §4.4). Color3/Color4 store vec3/vec4 but keep their meaning;
	// Quat values are rotations (serialized as Euler degrees by the serializers).
	class Value
	{
	public:
		Value() = default;

		static Value Bool(bool value);
		static Value Int(int64_t value);
		static Value Float(double value);
		static Value String(std::string value);
		static Value Vec2(const glm::vec2& value);
		static Value Vec3(const glm::vec3& value);
		static Value Vec4(const glm::vec4& value);
		static Value Quat(const glm::quat& value);
		static Value Color3(const glm::vec3& value);
		static Value Color4(const glm::vec4& value);
		static Value Enum(int64_t index);
		static Value Entity(UUID id);
		static Value Asset(AssetHandle handle, AssetType type = AssetType::None);
		static Value Array(ValueArray elements = {});
		static Value Map(ValueMap entries = {});

		ValueType GetType() const { return m_Type; }
		bool IsNone() const { return m_Type == ValueType::None; }
		bool IsNumber() const { return m_Type == ValueType::Int || m_Type == ValueType::Float; }

		// Typed accessors: assert the exact type (use the To... conversions for untrusted values).
		bool GetBool() const;
		int64_t GetInt() const;
		double GetFloat() const;
		const std::string& GetString() const;
		glm::vec2 GetVec2() const;
		glm::vec3 GetVec3() const;   // Vec3 or Color3
		glm::vec4 GetVec4() const;   // Vec4 or Color4
		glm::quat GetQuat() const;
		int64_t GetEnum() const;
		UUID GetEntity() const;
		const AssetReference& GetAsset() const;
		const ValueArray& GetArray() const;
		ValueArray& GetArray();
		const ValueMap& GetMap() const;
		ValueMap& GetMap();

		// Lenient conversions for values that come from outside (files, RPC, scripts): numbers
		// convert between Int and Float (Float to Int only when integral), Color3 and Vec3 (and
		// Color4 and Vec4) interchange, Enum converts to Int, an Array of N numbers converts to a
		// vecN, and rotations accept Euler degrees (Vec3 or [x, y, z]) or [x, y, z, w] quaternions
		// (normalized). Errors name the types involved.
		Result<bool> ToBool() const;
		Result<int64_t> ToInt() const;
		Result<double> ToFloat() const;
		Result<std::string> ToString() const;
		Result<glm::vec2> ToVec2() const;
		Result<glm::vec3> ToVec3() const;
		Result<glm::vec4> ToVec4() const;
		Result<glm::quat> ToQuat() const;

		// Map helpers.
		const Value* Find(std::string_view key) const;
		Value* Find(std::string_view key);
		void Set(std::string key, Value value); // replaces an existing key, else appends

		bool operator==(const Value& other) const;
		bool operator!=(const Value& other) const { return !(*this == other); }
	private:
		using Storage = std::variant<std::monostate, bool, int64_t, double, std::string, glm::vec2, glm::vec3, glm::vec4, glm::quat, EnumValue, EntityReference, AssetReference, ValueArray, ValueMap>;

		Value(ValueType type, Storage storage);
	private:
		ValueType m_Type = ValueType::None;
		Storage m_Storage;
	};

}
