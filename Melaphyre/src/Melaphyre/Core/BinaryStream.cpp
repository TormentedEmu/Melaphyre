#include "mppch.h"
#include "BinaryStream.h"

#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Core/Log.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace Melaphyre {

	void BinaryWriter::WriteU16(uint16_t value)
	{
		m_Bytes.push_back(static_cast<uint8_t>(value));
		m_Bytes.push_back(static_cast<uint8_t>(value >> 8));
	}

	void BinaryWriter::WriteU32(uint32_t value)
	{
		for (int shift = 0; shift < 32; shift += 8)
			m_Bytes.push_back(static_cast<uint8_t>(value >> shift));
	}

	void BinaryWriter::WriteU64(uint64_t value)
	{
		for (int shift = 0; shift < 64; shift += 8)
			m_Bytes.push_back(static_cast<uint8_t>(value >> shift));
	}

	void BinaryWriter::WriteF32(float value)
	{
		WriteU32(std::bit_cast<uint32_t>(value));
	}

	void BinaryWriter::WriteString(std::string_view text)
	{
		WriteU32(static_cast<uint32_t>(text.size()));
		m_Bytes.insert(m_Bytes.end(), text.begin(), text.end());
	}

	void BinaryWriter::WriteBytes(std::span<const uint8_t> bytes)
	{
		m_Bytes.insert(m_Bytes.end(), bytes.begin(), bytes.end());
	}

	void BinaryWriter::PatchU64(size_t offset, uint64_t value)
	{
		MP_CORE_ASSERT(offset + 8 <= m_Bytes.size(), "PatchU64: offset {} is past the {} bytes written", offset, m_Bytes.size());
		for (int i = 0; i < 8; i++)
			m_Bytes[offset + i] = static_cast<uint8_t>(value >> (i * 8));
	}

	bool BinaryReader::Take(uint64_t size, const uint8_t*& data)
	{
		if (m_Failed)
			return false;
		if (size > GetRemaining())
		{
			Fail(fmt::format("{} bytes wanted at offset {}, {} left", size, m_Position, GetRemaining()));
			return false;
		}
		data = m_Bytes.data() + m_Position;
		m_Position += size;
		return true;
	}

	uint8_t BinaryReader::ReadU8()
	{
		const uint8_t* data = nullptr;
		return Take(1, data) ? data[0] : 0;
	}

	uint16_t BinaryReader::ReadU16()
	{
		const uint8_t* data = nullptr;
		if (!Take(2, data))
			return 0;
		return static_cast<uint16_t>(data[0] | (data[1] << 8));
	}

	uint32_t BinaryReader::ReadU32()
	{
		const uint8_t* data = nullptr;
		if (!Take(4, data))
			return 0;
		uint32_t value = 0;
		for (int i = 3; i >= 0; i--)
			value = (value << 8) | data[i];
		return value;
	}

	uint64_t BinaryReader::ReadU64()
	{
		const uint8_t* data = nullptr;
		if (!Take(8, data))
			return 0;
		uint64_t value = 0;
		for (int i = 7; i >= 0; i--)
			value = (value << 8) | data[i];
		return value;
	}

	float BinaryReader::ReadF32()
	{
		return std::bit_cast<float>(ReadU32());
	}

	bool BinaryReader::ReadBool()
	{
		const uint8_t value = ReadU8();
		if (value > 1)
			Fail(fmt::format("{} is not a boolean (offset {})", value, m_Position - 1));
		return value == 1;
	}

	std::string BinaryReader::ReadString(uint32_t maxLength)
	{
		const uint32_t length = ReadU32();
		if (length > maxLength)
		{
			Fail(fmt::format("a string of {} bytes is longer than the limit of {}", length, maxLength));
			return {};
		}
		const std::span<const uint8_t> bytes = ReadBytes(length);
		return std::string(bytes.begin(), bytes.end());
	}

	std::span<const uint8_t> BinaryReader::ReadBytes(uint64_t size)
	{
		const uint8_t* data = nullptr;
		if (!Take(size, data))
			return {};
		return { data, static_cast<size_t>(size) };
	}

	namespace {

		// Copies little-endian 32-bit values: one memcpy on little-endian hosts (every target today).
		template<typename T>
		void CopyLittleEndian32(const uint8_t* data, std::span<T> values)
		{
			static_assert(sizeof(T) == 4);
			if constexpr (std::endian::native == std::endian::little)
				std::memcpy(values.data(), data, values.size_bytes());
			else
			{
				for (size_t i = 0; i < values.size(); i++)
				{
					const uint8_t* bytes = data + i * 4;
					const uint32_t value = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
					values[i] = std::bit_cast<T>(value);
				}
			}
		}

	}

	void BinaryReader::ReadF32Array(std::span<float> values)
	{
		const uint8_t* data = nullptr;
		if (!Take(values.size_bytes(), data))
		{
			std::fill(values.begin(), values.end(), 0.0f);
			return;
		}
		CopyLittleEndian32(data, values);
	}

	void BinaryReader::ReadU32Array(std::span<uint32_t> values)
	{
		const uint8_t* data = nullptr;
		if (!Take(values.size_bytes(), data))
		{
			std::fill(values.begin(), values.end(), 0u);
			return;
		}
		CopyLittleEndian32(data, values);
	}

	uint32_t BinaryReader::ReadCount(uint64_t minimumElementSize, uint64_t maxCount)
	{
		const uint32_t count = ReadU32();
		if (m_Failed)
			return 0;
		if (count > maxCount)
		{
			Fail(fmt::format("{} elements exceed the limit of {}", count, maxCount));
			return 0;
		}
		if (minimumElementSize > 0 && count > GetRemaining() / minimumElementSize)
		{
			Fail(fmt::format("{} elements of at least {} bytes cannot fit in the {} bytes left", count, minimumElementSize, GetRemaining()));
			return 0;
		}
		return count;
	}

	void BinaryReader::Fail(std::string_view reason)
	{
		if (m_Failed)
			return;
		m_Failed = true;
		m_Error = std::string(reason);
	}

}
