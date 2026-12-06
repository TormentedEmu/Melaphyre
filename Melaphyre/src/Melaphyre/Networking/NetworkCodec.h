#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Reflection/Value.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The byte-level encoding of the network protocol (Docs/Design/Networking.md §5): little-endian
// integers, LEB128 varints, finite floats, UTF-8 strings and the binary form of reflection Values.

namespace Melaphyre {

	// Appends encoded values to a growing buffer.
	class NetworkWriter
	{
	public:
		void WriteU8(uint8_t value);
		void WriteU64(uint64_t value);  // 8 bytes, little-endian
		void WriteVarint(uint64_t value); // unsigned LEB128
		void WriteSignedVarint(int64_t value); // zigzag + LEB128
		void WriteF32(float value);
		void WriteF64(double value);
		void WriteVec3(const glm::vec3& value);
		void WriteString(std::string_view text); // varint byte length + bytes
		// A unit quaternion as 4 x int16 (components x 32767): under 0.01 degrees of error.
		void WriteQuantizedQuat(const glm::quat& rotation);

		const std::vector<uint8_t>& GetData() const { return m_Data; }
		size_t GetSize() const { return m_Data.size(); }
		void Clear() { m_Data.clear(); }
	private:
		std::vector<uint8_t> m_Data;
	};

	// Reads encoded values from untrusted bytes. Every read checks the remaining length and the value's
	// rules (varints of at most 10 bytes without overflow, finite floats, valid UTF-8, lengths within the
	// caller's limit); the first failure is kept in GetError() and every later read fails too.
	class NetworkReader
	{
	public:
		explicit NetworkReader(std::span<const uint8_t> data);

		bool ReadU8(uint8_t& value);
		bool ReadU64(uint64_t& value);
		bool ReadVarint(uint64_t& value);
		// A varint that must fit `maximum` (inclusive).
		bool ReadVarint(uint32_t& value, uint32_t maximum);
		bool ReadSignedVarint(int64_t& value);
		bool ReadF32(float& value);
		bool ReadF64(double& value);
		bool ReadVec3(glm::vec3& value);
		bool ReadString(std::string& text, size_t maxLength);
		bool ReadQuantizedQuat(glm::quat& rotation);

		// Fails unless every byte was read (trailing bytes are malformed).
		bool ExpectEnd();
		bool IsAtEnd() const { return m_Position == m_Data.size(); }
		size_t GetPosition() const { return m_Position; }
		bool HasError() const { return !m_Error.empty(); }
		const std::string& GetError() const { return m_Error; }
		// Records a failure the caller found (the first one wins); returns false.
		bool Fail(std::string message);
	private:
		bool Require(size_t bytes, std::string_view what);
	private:
		std::span<const uint8_t> m_Data;
		size_t m_Position = 0;
		std::string m_Error;
	};

	// Entity references in Values travel as network IDs (0 = none).
	class INetworkEntityMapper
	{
	public:
		virtual ~INetworkEntityMapper() = default;
		// The network ID of a local entity, or nullopt when it is not networked.
		virtual std::optional<uint32_t> ToNetworkId(UUID entity) const = 0;
		// The local entity of a network ID, or 0 when there is none.
		virtual UUID FromNetworkId(uint32_t networkId) const = 0;
	};

	struct NetworkValueLimits
	{
		uint32_t MaxDepth = 16;        // nesting of arrays and maps
		uint32_t MaxElements = 4096;   // Values in one encoded Value, the root included
		size_t MaxStringLength = 64 * 1024;
	};

	// Encodes `value` (Docs/Design/Networking.md §5.1). Fails for non-finite numbers, invalid UTF-8,
	// exceeded limits and entities without a network ID; nothing usable is left in `writer` then.
	Result<void> EncodeNetworkValue(NetworkWriter& writer, const Value& value, const INetworkEntityMapper* entities, const NetworkValueLimits& limits = {});
	// Decodes a Value; false (the reason in reader.GetError()) for anything malformed.
	bool DecodeNetworkValue(NetworkReader& reader, Value& value, const INetworkEntityMapper* entities, const NetworkValueLimits& limits = {});

}
