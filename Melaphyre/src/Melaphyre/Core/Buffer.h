#pragma once

#include <cstdint>
#include <memory>
#include <span>

namespace Melaphyre {

	// A non-owning view of a block of bytes. Copying a Buffer copies the view, not the bytes; the
	// memory belongs to someone else (usually a ScopedBuffer) and must outlive the view.
	struct Buffer
	{
		uint8_t* Data = nullptr;
		uint64_t Size = 0;

		Buffer() = default;
		Buffer(void* data, uint64_t size)
			: Data(static_cast<uint8_t*>(data)), Size(size)
		{
		}

		template<typename T>
		T* As() const
		{
			return reinterpret_cast<T*>(Data);
		}

		std::span<uint8_t> GetSpan() const { return { Data, static_cast<size_t>(Size) }; }
		explicit operator bool() const { return Data != nullptr; }
	};

	// Owns a heap block of bytes and releases it on destruction. Move-only.
	class ScopedBuffer
	{
	public:
		ScopedBuffer() = default;
		// Allocates `size` uninitialized bytes.
		explicit ScopedBuffer(uint64_t size);
		ScopedBuffer(ScopedBuffer&& other) noexcept;
		ScopedBuffer& operator=(ScopedBuffer&& other) noexcept;
		ScopedBuffer(const ScopedBuffer&) = delete;
		ScopedBuffer& operator=(const ScopedBuffer&) = delete;
		~ScopedBuffer() = default;

		// A new buffer holding a copy of the `size` bytes at `data`.
		static ScopedBuffer Copy(const void* data, uint64_t size);
		static ScopedBuffer Copy(Buffer source) { return Copy(source.Data, source.Size); }

		// Replaces the contents with `size` uninitialized bytes.
		void Allocate(uint64_t size);
		// Frees the memory; the buffer becomes empty.
		void Release();
		// Sets every byte to zero.
		void ZeroInitialize();

		uint8_t* Data() { return m_Data.get(); }
		const uint8_t* Data() const { return m_Data.get(); }
		uint64_t Size() const { return m_Size; }

		template<typename T>
		T* As()
		{
			return reinterpret_cast<T*>(m_Data.get());
		}

		template<typename T>
		const T* As() const
		{
			return reinterpret_cast<const T*>(m_Data.get());
		}

		// A view of the owned bytes, valid while this buffer is alive and not reallocated.
		Buffer GetView() { return Buffer(m_Data.get(), m_Size); }
		std::span<uint8_t> GetSpan() { return { m_Data.get(), static_cast<size_t>(m_Size) }; }
		std::span<const uint8_t> GetSpan() const { return { m_Data.get(), static_cast<size_t>(m_Size) }; }
		explicit operator bool() const { return m_Data != nullptr; }
	private:
		std::unique_ptr<uint8_t[]> m_Data;
		uint64_t m_Size = 0;
	};

}
