#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// Little-endian binary encoding with fixed-size integers and IEEE-754 floats (bit patterns), so the
	// bytes are the same on every platform. Used by the import cache's artifacts and package archives
	// (Docs/Design/AssetPipeline.md).
	class BinaryWriter
	{
	public:
		void WriteU8(uint8_t value) { m_Bytes.push_back(value); }
		void WriteU16(uint16_t value);
		void WriteU32(uint32_t value);
		void WriteU64(uint64_t value);
		void WriteI32(int32_t value) { WriteU32(static_cast<uint32_t>(value)); }
		void WriteF32(float value);
		void WriteBool(bool value) { WriteU8(value ? 1 : 0); }
		// A u32 length, then the bytes.
		void WriteString(std::string_view text);
		// The bytes alone (the reader must know their size).
		void WriteBytes(std::span<const uint8_t> bytes);

		size_t GetSize() const { return m_Bytes.size(); }
		const std::vector<uint8_t>& GetBytes() const { return m_Bytes; }
		std::vector<uint8_t> TakeBytes() { return std::move(m_Bytes); }
		// Overwrites 8 bytes at `offset` (a size or offset known only after later writes).
		void PatchU64(size_t offset, uint64_t value);
	private:
		std::vector<uint8_t> m_Bytes;
	};

	// Reads what a BinaryWriter wrote, from untrusted bytes: every read checks the bytes left; after the
	// first failure every read returns zero and the reader stays failed (check IsOk() once at the end, or
	// before using a value to size anything). Counts are checked against the bytes left before callers
	// allocate (ReadCount), so a corrupt count can never ask for gigabytes.
	class BinaryReader
	{
	public:
		static constexpr uint32_t DefaultMaxStringLength = 64 * 1024;

		explicit BinaryReader(std::span<const uint8_t> bytes)
			: m_Bytes(bytes)
		{
		}

		uint8_t ReadU8();
		uint16_t ReadU16();
		uint32_t ReadU32();
		uint64_t ReadU64();
		int32_t ReadI32() { return static_cast<int32_t>(ReadU32()); }
		float ReadF32();
		// Any byte other than 0 or 1 fails.
		bool ReadBool();
		std::string ReadString(uint32_t maxLength = DefaultMaxStringLength);
		// `size` bytes without copying (empty on failure); valid as long as the reader's bytes are.
		std::span<const uint8_t> ReadBytes(uint64_t size);
		// Fills `values` with consecutive values (as many ReadF32()/ReadU32() calls would, but in one
		// copy); zeros on failure.
		void ReadF32Array(std::span<float> values);
		void ReadU32Array(std::span<uint32_t> values);
		// A u32 element count whose elements take at least `minimumElementSize` bytes each: fails (and
		// returns 0) when that many cannot fit in the bytes left, or when it exceeds `maxCount`.
		uint32_t ReadCount(uint64_t minimumElementSize, uint64_t maxCount = UINT32_MAX);

		// Marks the reader failed with a reason (a value read successfully was invalid).
		void Fail(std::string_view reason);

		bool IsOk() const { return !m_Failed; }
		bool IsAtEnd() const { return m_Position == m_Bytes.size(); }
		uint64_t GetPosition() const { return m_Position; }
		uint64_t GetRemaining() const { return m_Bytes.size() - m_Position; }
		// Why the reader failed ("" while it has not).
		const std::string& GetError() const { return m_Error; }
	private:
		bool Take(uint64_t size, const uint8_t*& data);
	private:
		std::span<const uint8_t> m_Bytes;
		uint64_t m_Position = 0;
		bool m_Failed = false;
		std::string m_Error;
	};

}
