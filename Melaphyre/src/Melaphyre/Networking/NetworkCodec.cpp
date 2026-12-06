#include "mppch.h"
#include "NetworkCodec.h"

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Unicode.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string_view>

namespace Melaphyre {

	namespace {

		constexpr size_t MaxVarintBytes = 10;
		constexpr float QuaternionScale = 32767.0f;
		// A decoded rotation shorter than this is not a rotation (a hostile peer's zeros).
		constexpr float MinQuaternionLength = 1e-3f;

		bool IsFinite(const glm::vec4& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
		}

		int16_t QuantizeComponent(float value)
		{
			return static_cast<int16_t>(std::lround(std::clamp(value, -1.0f, 1.0f) * QuaternionScale));
		}

		struct EncodeState
		{
			const INetworkEntityMapper* Entities = nullptr;
			const NetworkValueLimits& Limits;
			uint32_t Elements = 0;
		};

		Result<void> CheckString(std::string_view text, const NetworkValueLimits& limits, std::string_view what)
		{
			if (text.size() > limits.MaxStringLength)
				return Error("{} of {} bytes is longer than the limit of {}", what, text.size(), limits.MaxStringLength);
			if (!Unicode::IsValidUTF8(text))
				return Error("{} is not valid UTF-8", what);
			return {};
		}

		Result<void> CheckFinite(std::span<const float> values, ValueType type)
		{
			for (float value : values)
			{
				if (!std::isfinite(value))
					return Error("a {} with a component that is not a finite number", ValueTypeToString(type));
			}
			return {};
		}

		Result<void> Encode(NetworkWriter& writer, const Value& value, EncodeState& state, uint32_t depth)
		{
			if (++state.Elements > state.Limits.MaxElements)
				return Error("more than {} values", state.Limits.MaxElements);
			const ValueType type = value.GetType();
			writer.WriteU8(static_cast<uint8_t>(type));
			switch (type)
			{
				case ValueType::None: return {};
				case ValueType::Bool: writer.WriteU8(value.GetBool() ? 1 : 0); return {};
				case ValueType::Int: writer.WriteSignedVarint(value.GetInt()); return {};
				case ValueType::Enum: writer.WriteSignedVarint(value.GetEnum()); return {};
				case ValueType::Float:
					if (!std::isfinite(value.GetFloat()))
						return Error("a number that is not finite ({})", value.GetFloat());
					writer.WriteF64(value.GetFloat());
					return {};
				case ValueType::String:
					if (Result<void> checked = CheckString(value.GetString(), state.Limits, "a string"); checked.IsError())
						return checked;
					writer.WriteString(value.GetString());
					return {};
				case ValueType::Vec2:
				{
					const glm::vec2 v = value.GetVec2();
					const float components[] = { v.x, v.y };
					if (Result<void> finite = CheckFinite(components, type); finite.IsError())
						return finite;
					for (float component : components)
						writer.WriteF32(component);
					return {};
				}
				case ValueType::Vec3:
				case ValueType::Color3:
				{
					const glm::vec3 v = value.GetVec3();
					const float components[] = { v.x, v.y, v.z };
					if (Result<void> finite = CheckFinite(components, type); finite.IsError())
						return finite;
					writer.WriteVec3(v);
					return {};
				}
				case ValueType::Vec4:
				case ValueType::Color4:
				{
					const glm::vec4 v = value.GetVec4();
					const float components[] = { v.x, v.y, v.z, v.w };
					if (Result<void> finite = CheckFinite(components, type); finite.IsError())
						return finite;
					for (float component : components)
						writer.WriteF32(component);
					return {};
				}
				case ValueType::Quat:
				{
					const glm::quat q = value.GetQuat();
					const float components[] = { q.x, q.y, q.z, q.w };
					if (Result<void> finite = CheckFinite(components, type); finite.IsError())
						return finite;
					for (float component : components)
						writer.WriteF32(component);
					return {};
				}
				case ValueType::Entity:
				{
					const UUID entity = value.GetEntity();
					if (entity == 0)
					{
						writer.WriteVarint(0);
						return {};
					}
					if (!state.Entities)
						return Error("entities cannot be sent here");
					const std::optional<uint32_t> networkId = state.Entities->ToNetworkId(entity);
					if (!networkId)
						return Error("entity {} has no network identity (only spawned or scene-placed networked entities can be sent)", entity);
					writer.WriteVarint(*networkId);
					return {};
				}
				case ValueType::Asset:
				{
					const AssetReference& asset = value.GetAsset();
					writer.WriteU64(static_cast<uint64_t>(asset.Handle));
					writer.WriteU8(static_cast<uint8_t>(asset.Type));
					return {};
				}
				case ValueType::Array:
				{
					if (depth >= state.Limits.MaxDepth)
						return Error("values nested deeper than {} levels", state.Limits.MaxDepth);
					const ValueArray& elements = value.GetArray();
					writer.WriteVarint(elements.size());
					for (const Value& element : elements)
					{
						if (Result<void> encoded = Encode(writer, element, state, depth + 1); encoded.IsError())
							return encoded;
					}
					return {};
				}
				case ValueType::Map:
				{
					if (depth >= state.Limits.MaxDepth)
						return Error("values nested deeper than {} levels", state.Limits.MaxDepth);
					const ValueMap& entries = value.GetMap();
					writer.WriteVarint(entries.size());
					for (const auto& [key, element] : entries)
					{
						if (Result<void> checked = CheckString(key, state.Limits, "a key"); checked.IsError())
							return checked;
						writer.WriteString(key);
						if (Result<void> encoded = Encode(writer, element, state, depth + 1); encoded.IsError())
							return encoded;
					}
					return {};
				}
			}
			return Error("a value of an unknown type");
		}

		struct DecodeState
		{
			const INetworkEntityMapper* Entities = nullptr;
			const NetworkValueLimits& Limits;
			uint32_t Elements = 0;
		};

		bool ReadFloats(NetworkReader& reader, float* components, size_t count)
		{
			for (size_t i = 0; i < count; i++)
			{
				if (!reader.ReadF32(components[i]))
					return false;
			}
			return true;
		}

		bool Decode(NetworkReader& reader, Value& value, DecodeState& state, uint32_t depth)
		{
			if (++state.Elements > state.Limits.MaxElements)
				return reader.Fail(fmt::format("more than {} values", state.Limits.MaxElements));
			uint8_t tag = 0;
			if (!reader.ReadU8(tag))
				return false;
			switch (static_cast<ValueType>(tag))
			{
				case ValueType::None: value = Value(); return true;
				case ValueType::Bool:
				{
					uint8_t flag = 0;
					if (!reader.ReadU8(flag))
						return false;
					if (flag > 1)
						return reader.Fail(fmt::format("a boolean of {}", flag));
					value = Value::Bool(flag == 1);
					return true;
				}
				case ValueType::Int:
				case ValueType::Enum:
				{
					int64_t number = 0;
					if (!reader.ReadSignedVarint(number))
						return false;
					value = static_cast<ValueType>(tag) == ValueType::Int ? Value::Int(number) : Value::Enum(number);
					return true;
				}
				case ValueType::Float:
				{
					double number = 0.0;
					if (!reader.ReadF64(number))
						return false;
					value = Value::Float(number);
					return true;
				}
				case ValueType::String:
				{
					std::string text;
					if (!reader.ReadString(text, state.Limits.MaxStringLength))
						return false;
					value = Value::String(std::move(text));
					return true;
				}
				case ValueType::Vec2:
				{
					float c[2] = {};
					if (!ReadFloats(reader, c, 2))
						return false;
					value = Value::Vec2(glm::vec2(c[0], c[1]));
					return true;
				}
				case ValueType::Vec3:
				case ValueType::Color3:
				{
					glm::vec3 v(0.0f);
					if (!reader.ReadVec3(v))
						return false;
					value = static_cast<ValueType>(tag) == ValueType::Vec3 ? Value::Vec3(v) : Value::Color3(v);
					return true;
				}
				case ValueType::Vec4:
				case ValueType::Color4:
				{
					float c[4] = {};
					if (!ReadFloats(reader, c, 4))
						return false;
					const glm::vec4 v(c[0], c[1], c[2], c[3]);
					value = static_cast<ValueType>(tag) == ValueType::Vec4 ? Value::Vec4(v) : Value::Color4(v);
					return true;
				}
				case ValueType::Quat:
				{
					float c[4] = {};
					if (!ReadFloats(reader, c, 4))
						return false;
					value = Value::Quat(glm::quat(c[3], c[0], c[1], c[2]));
					return true;
				}
				case ValueType::Entity:
				{
					uint32_t networkId = 0;
					if (!reader.ReadVarint(networkId, UINT32_MAX))
						return false;
					const UUID entity = networkId != 0 && state.Entities ? state.Entities->FromNetworkId(networkId) : UUID(0);
					value = Value::Entity(entity);
					return true;
				}
				case ValueType::Asset:
				{
					uint64_t handle = 0;
					uint8_t type = 0;
					if (!reader.ReadU64(handle) || !reader.ReadU8(type))
						return false;
					if (type > static_cast<uint8_t>(LastAssetType))
						return reader.Fail(fmt::format("an asset of unknown type {}", type));
					value = Value::Asset(UUID(handle), static_cast<AssetType>(type));
					return true;
				}
				case ValueType::Array:
				{
					if (depth >= state.Limits.MaxDepth)
						return reader.Fail(fmt::format("values nested deeper than {} levels", state.Limits.MaxDepth));
					uint32_t count = 0;
					if (!reader.ReadVarint(count, state.Limits.MaxElements))
						return false;
					ValueArray elements;
					elements.reserve(std::min<uint32_t>(count, 64));
					for (uint32_t i = 0; i < count; i++)
					{
						Value element;
						if (!Decode(reader, element, state, depth + 1))
							return false;
						elements.push_back(std::move(element));
					}
					value = Value::Array(std::move(elements));
					return true;
				}
				case ValueType::Map:
				{
					if (depth >= state.Limits.MaxDepth)
						return reader.Fail(fmt::format("values nested deeper than {} levels", state.Limits.MaxDepth));
					uint32_t count = 0;
					if (!reader.ReadVarint(count, state.Limits.MaxElements))
						return false;
					ValueMap entries;
					entries.reserve(std::min<uint32_t>(count, 64));
					for (uint32_t i = 0; i < count; i++)
					{
						std::string key;
						Value element;
						if (!reader.ReadString(key, state.Limits.MaxStringLength) || !Decode(reader, element, state, depth + 1))
							return false;
						entries.emplace_back(std::move(key), std::move(element));
					}
					// The map is complete: views into its keys stay valid while they are compared.
					std::vector<std::string_view> keys;
					keys.reserve(entries.size());
					for (const auto& entry : entries)
						keys.push_back(entry.first);
					std::sort(keys.begin(), keys.end());
					if (std::adjacent_find(keys.begin(), keys.end()) != keys.end())
						return reader.Fail("a map with a duplicate key");
					value = Value::Map(std::move(entries));
					return true;
				}
			}
			return reader.Fail(fmt::format("a value of unknown type {}", tag));
		}

	}

	void NetworkWriter::WriteU8(uint8_t value)
	{
		m_Data.push_back(value);
	}

	void NetworkWriter::WriteU64(uint64_t value)
	{
		for (int i = 0; i < 8; i++)
			m_Data.push_back(static_cast<uint8_t>(value >> (8 * i)));
	}

	void NetworkWriter::WriteVarint(uint64_t value)
	{
		while (value >= 0x80)
		{
			m_Data.push_back(static_cast<uint8_t>(value | 0x80));
			value >>= 7;
		}
		m_Data.push_back(static_cast<uint8_t>(value));
	}

	void NetworkWriter::WriteSignedVarint(int64_t value)
	{
		WriteVarint((static_cast<uint64_t>(value) << 1) ^ static_cast<uint64_t>(value >> 63));
	}

	void NetworkWriter::WriteF32(float value)
	{
		const uint32_t bits = std::bit_cast<uint32_t>(value);
		for (int i = 0; i < 4; i++)
			m_Data.push_back(static_cast<uint8_t>(bits >> (8 * i)));
	}

	void NetworkWriter::WriteF64(double value)
	{
		WriteU64(std::bit_cast<uint64_t>(value));
	}

	void NetworkWriter::WriteVec3(const glm::vec3& value)
	{
		WriteF32(value.x);
		WriteF32(value.y);
		WriteF32(value.z);
	}

	void NetworkWriter::WriteString(std::string_view text)
	{
		WriteVarint(text.size());
		m_Data.insert(m_Data.end(), text.begin(), text.end());
	}

	void NetworkWriter::WriteQuantizedQuat(const glm::quat& rotation)
	{
		const float length = glm::length(rotation);
		const glm::quat unit = length > MinQuaternionLength && std::isfinite(length) ? rotation / length : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		for (float component : { unit.x, unit.y, unit.z, unit.w })
		{
			const uint16_t bits = static_cast<uint16_t>(QuantizeComponent(component));
			m_Data.push_back(static_cast<uint8_t>(bits));
			m_Data.push_back(static_cast<uint8_t>(bits >> 8));
		}
	}

	NetworkReader::NetworkReader(std::span<const uint8_t> data)
		: m_Data(data)
	{
	}

	bool NetworkReader::Fail(std::string message)
	{
		if (m_Error.empty())
			m_Error = fmt::format("{} (at byte {})", message, m_Position);
		return false;
	}

	bool NetworkReader::Require(size_t bytes, std::string_view what)
	{
		if (HasError())
			return false;
		if (m_Data.size() - m_Position < bytes)
			return Fail(fmt::format("the data ends inside {}", what));
		return true;
	}

	bool NetworkReader::ReadU8(uint8_t& value)
	{
		if (!Require(1, "a byte"))
			return false;
		value = m_Data[m_Position++];
		return true;
	}

	bool NetworkReader::ReadU64(uint64_t& value)
	{
		if (!Require(8, "a 64-bit integer"))
			return false;
		value = 0;
		for (int i = 0; i < 8; i++)
			value |= static_cast<uint64_t>(m_Data[m_Position++]) << (8 * i);
		return true;
	}

	bool NetworkReader::ReadVarint(uint64_t& value)
	{
		if (HasError())
			return false;
		value = 0;
		// Ends by the tenth byte at the latest: it may only hold bit 63 (no continuation bit).
		for (size_t i = 0;; i++)
		{
			if (!Require(1, "a varint"))
				return false;
			const uint8_t byte = m_Data[m_Position++];
			if (i == MaxVarintBytes - 1 && byte > 1)
				return Fail("a varint longer than 10 bytes or larger than 64 bits");
			value |= static_cast<uint64_t>(byte & 0x7F) << (7 * i);
			if ((byte & 0x80) == 0)
				return true;
		}
	}

	bool NetworkReader::ReadVarint(uint32_t& value, uint32_t maximum)
	{
		uint64_t wide = 0;
		if (!ReadVarint(wide))
			return false;
		if (wide > maximum)
			return Fail(fmt::format("{} is more than the limit of {}", wide, maximum));
		value = static_cast<uint32_t>(wide);
		return true;
	}

	bool NetworkReader::ReadSignedVarint(int64_t& value)
	{
		uint64_t encoded = 0;
		if (!ReadVarint(encoded))
			return false;
		value = static_cast<int64_t>((encoded >> 1) ^ (0 - (encoded & 1)));
		return true;
	}

	bool NetworkReader::ReadF32(float& value)
	{
		if (!Require(4, "a 32-bit float"))
			return false;
		uint32_t bits = 0;
		for (int i = 0; i < 4; i++)
			bits |= static_cast<uint32_t>(m_Data[m_Position++]) << (8 * i);
		value = std::bit_cast<float>(bits);
		if (!std::isfinite(value))
			return Fail("a number that is not finite");
		return true;
	}

	bool NetworkReader::ReadF64(double& value)
	{
		uint64_t bits = 0;
		if (!ReadU64(bits))
			return false;
		value = std::bit_cast<double>(bits);
		if (!std::isfinite(value))
			return Fail("a number that is not finite");
		return true;
	}

	bool NetworkReader::ReadVec3(glm::vec3& value)
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
		if (!ReadF32(x) || !ReadF32(y) || !ReadF32(z))
			return false;
		value = glm::vec3(x, y, z);
		return true;
	}

	bool NetworkReader::ReadString(std::string& text, size_t maxLength)
	{
		uint64_t length = 0;
		if (!ReadVarint(length))
			return false;
		if (length > maxLength)
			return Fail(fmt::format("a string of {} bytes (the limit is {})", length, maxLength));
		if (!Require(static_cast<size_t>(length), "a string"))
			return false;
		text.assign(reinterpret_cast<const char*>(m_Data.data() + m_Position), static_cast<size_t>(length));
		m_Position += static_cast<size_t>(length);
		if (!Unicode::IsValidUTF8(text))
			return Fail("a string that is not valid UTF-8");
		return true;
	}

	bool NetworkReader::ReadQuantizedQuat(glm::quat& rotation)
	{
		if (!Require(8, "a rotation"))
			return false;
		float components[4] = {};
		for (float& component : components)
		{
			const uint16_t bits = static_cast<uint16_t>(m_Data[m_Position] | (m_Data[m_Position + 1] << 8));
			m_Position += 2;
			component = static_cast<float>(static_cast<int16_t>(bits)) / QuaternionScale;
		}
		const glm::vec4 vector(components[0], components[1], components[2], components[3]);
		const float length = glm::length(vector);
		if (!IsFinite(vector) || length < MinQuaternionLength)
			return Fail("a rotation of zero length");
		rotation = glm::quat(vector.w, vector.x, vector.y, vector.z) / length;
		return true;
	}

	bool NetworkReader::ExpectEnd()
	{
		if (HasError())
			return false;
		if (!IsAtEnd())
			return Fail(fmt::format("{} bytes after the end of the message", m_Data.size() - m_Position));
		return true;
	}

	Result<void> EncodeNetworkValue(NetworkWriter& writer, const Value& value, const INetworkEntityMapper* entities, const NetworkValueLimits& limits)
	{
		EncodeState state{ entities, limits, 0 };
		return Encode(writer, value, state, 0);
	}

	bool DecodeNetworkValue(NetworkReader& reader, Value& value, const INetworkEntityMapper* entities, const NetworkValueLimits& limits)
	{
		DecodeState state{ entities, limits, 0 };
		return Decode(reader, value, state, 0);
	}

}
