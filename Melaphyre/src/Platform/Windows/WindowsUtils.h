#pragma once

#include "Melaphyre/Core/Unicode.h"

#include <Windows.h>

#include <string>
#include <string_view>

namespace Melaphyre::Windows {

	// The system's description of a Win32 error code, in UTF-8, followed by the code itself.
	inline std::string FormatError(DWORD error)
	{
		wchar_t* buffer = nullptr;
		const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			nullptr, error, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);

		std::string message;
		if (length > 0 && buffer)
		{
			std::wstring_view text(buffer, length);
			while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ' || text.back() == L'.'))
				text.remove_suffix(1);
			message = Unicode::ToUTF8(text);
		}
		if (buffer)
			LocalFree(buffer);

		if (message.empty())
			message = "unknown error";
		return message + " (error " + std::to_string(error) + ")";
	}

	inline std::string FormatLastError()
	{
		return FormatError(GetLastError());
	}

	// Closes a Win32 handle on destruction.
	class ScopedHandle
	{
	public:
		ScopedHandle() = default;
		explicit ScopedHandle(HANDLE handle)
			: m_Handle(handle)
		{
		}

		~ScopedHandle() { Reset(); }

		ScopedHandle(const ScopedHandle&) = delete;
		ScopedHandle& operator=(const ScopedHandle&) = delete;
		ScopedHandle(ScopedHandle&& other) noexcept
			: m_Handle(other.Release())
		{
		}

		ScopedHandle& operator=(ScopedHandle&& other) noexcept
		{
			if (this != &other)
				Reset(other.Release());
			return *this;
		}

		HANDLE Get() const { return m_Handle; }
		bool IsValid() const { return m_Handle != nullptr && m_Handle != INVALID_HANDLE_VALUE; }

		HANDLE Release()
		{
			HANDLE handle = m_Handle;
			m_Handle = nullptr;
			return handle;
		}

		void Reset(HANDLE handle = nullptr)
		{
			if (IsValid())
				CloseHandle(m_Handle);
			m_Handle = handle;
		}
	private:
		HANDLE m_Handle = nullptr;
	};

}
