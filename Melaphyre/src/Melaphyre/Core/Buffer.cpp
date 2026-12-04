#include "mppch.h"
#include "Buffer.h"

#include <cstring>
#include <utility>

namespace Melaphyre {

	ScopedBuffer::ScopedBuffer(uint64_t size)
	{
		Allocate(size);
	}

	ScopedBuffer::ScopedBuffer(ScopedBuffer&& other) noexcept
		: m_Data(std::move(other.m_Data)), m_Size(std::exchange(other.m_Size, 0))
	{
	}

	ScopedBuffer& ScopedBuffer::operator=(ScopedBuffer&& other) noexcept
	{
		if (this != &other)
		{
			m_Data = std::move(other.m_Data);
			m_Size = std::exchange(other.m_Size, 0);
		}
		return *this;
	}

	ScopedBuffer ScopedBuffer::Copy(const void* data, uint64_t size)
	{
		ScopedBuffer result(size);
		if (size > 0)
			std::memcpy(result.m_Data.get(), data, static_cast<size_t>(size));
		return result;
	}

	void ScopedBuffer::Allocate(uint64_t size)
	{
		Release();
		if (size == 0)
			return;

		m_Data = std::make_unique_for_overwrite<uint8_t[]>(static_cast<size_t>(size));
		m_Size = size;
	}

	void ScopedBuffer::Release()
	{
		m_Data.reset();
		m_Size = 0;
	}

	void ScopedBuffer::ZeroInitialize()
	{
		if (m_Data)
			std::memset(m_Data.get(), 0, static_cast<size_t>(m_Size));
	}

}
