#include "mppch.h"
#include "Melaphyre/Core/FileSystem.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/UUID.h"
#include "Platform/Windows/WindowsUtils.h"

#include <Windows.h>
#include <ShlObj.h>
#include <sddl.h>

namespace Melaphyre {

	Result<std::filesystem::path> FileSystem::GetExecutablePath()
	{
		std::wstring buffer(MAX_PATH, L'\0');
		for (;;)
		{
			const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
			if (length == 0)
				return Error("Cannot determine the executable path: {}", Windows::FormatLastError());
			if (length < buffer.size())
			{
				buffer.resize(length);
				return std::filesystem::path(buffer);
			}
			if (buffer.size() >= 32768)
				return Error("Cannot determine the executable path: the path is longer than 32767 characters");
			buffer.resize(buffer.size() * 2);
		}
	}

	Result<std::filesystem::path> FileSystem::GetUserDataDirectory()
	{
		PWSTR folder = nullptr;
		const HRESULT result = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &folder);
		if (FAILED(result) || !folder)
		{
			if (folder)
				CoTaskMemFree(folder);
			return Error("Cannot locate the local application data folder: {}", Windows::FormatError(static_cast<DWORD>(result)));
		}

		std::filesystem::path directory = std::filesystem::path(folder) / L"Melaphyre";
		CoTaskMemFree(folder);
		return directory;
	}

	Result<std::filesystem::path> FileSystem::GetUserLogDirectory()
	{
		PWSTR folder = nullptr;
		const HRESULT result = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &folder);
		if (FAILED(result) || !folder)
		{
			if (folder)
				CoTaskMemFree(folder);
			return Error("Cannot locate the local application data folder: {}", Windows::FormatError(static_cast<DWORD>(result)));
		}

		std::filesystem::path directory = std::filesystem::path(folder) / L"Melaphyre" / L"Logs";
		CoTaskMemFree(folder);
		return directory;
	}

	namespace {

		// A security descriptor whose protected DACL grants the current user, and nobody else, full
		// access. Freed with LocalFree.
		class OwnerOnlySecurity
		{
		public:
			OwnerOnlySecurity() = default;
			OwnerOnlySecurity(const OwnerOnlySecurity&) = delete;
			OwnerOnlySecurity& operator=(const OwnerOnlySecurity&) = delete;
			~OwnerOnlySecurity()
			{
				if (m_Descriptor)
					LocalFree(m_Descriptor);
			}

			Result<void> Create()
			{
				Windows::ScopedHandle token;
				HANDLE tokenHandle = nullptr;
				if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tokenHandle))
					return Error("cannot read the process token: {}", Windows::FormatLastError());
				token.Reset(tokenHandle);

				DWORD size = 0;
				GetTokenInformation(token.Get(), TokenUser, nullptr, 0, &size);
				std::vector<std::byte> buffer(size);
				if (size == 0 || !GetTokenInformation(token.Get(), TokenUser, buffer.data(), size, &size))
					return Error("cannot read the current user: {}", Windows::FormatLastError());
				const TOKEN_USER* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());

				LPWSTR sidText = nullptr;
				if (!ConvertSidToStringSidW(user->User.Sid, &sidText))
					return Error("cannot format the current user: {}", Windows::FormatLastError());
				std::wstring descriptor;
				try
				{
					descriptor = std::wstring(L"D:P(A;;FA;;;") + sidText + L")";
				}
				catch (...)
				{
					LocalFree(sidText);
					throw;
				}
				LocalFree(sidText);

				if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(descriptor.c_str(), SDDL_REVISION_1, &m_Descriptor, nullptr))
					return Error("cannot build a security descriptor: {}", Windows::FormatLastError());
				m_Attributes.nLength = sizeof(m_Attributes);
				m_Attributes.lpSecurityDescriptor = m_Descriptor;
				m_Attributes.bInheritHandle = FALSE;
				return {};
			}

			SECURITY_ATTRIBUTES* Get() { return &m_Attributes; }
		private:
			PSECURITY_DESCRIPTOR m_Descriptor = nullptr;
			SECURITY_ATTRIBUTES m_Attributes = {};
		};

		Result<void> WriteAtomic(const std::filesystem::path& path, std::span<const uint8_t> data, SECURITY_ATTRIBUTES* security)
		{
			if (path.empty() || !path.has_filename())
				return Error("Cannot write '{}': not a file path", path);

			// The temporary file lives in the same directory so the final rename never crosses volumes
			// (a rename keeps the file's security descriptor).
			std::filesystem::path temporary = path;
			temporary += fmt::format(".{:016x}.tmp", static_cast<uint64_t>(UUID())); // ASCII only

			Windows::ScopedHandle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, security, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)); // NORMAL: attributes survive the rename
			if (!file.IsValid())
				return Error("Cannot write '{}': {}", path, Windows::FormatLastError());

			auto discard = [&](std::string message) {
				file.Reset();
				DeleteFileW(temporary.c_str());
				return Error("Cannot write '{}': {}", path, message);
			};

			size_t written = 0;
			while (written < data.size())
			{
				const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - written, 64u * 1024u * 1024u));
				DWORD count = 0;
				if (!WriteFile(file.Get(), data.data() + written, chunk, &count, nullptr) || count == 0)
					return discard(Windows::FormatLastError());
				written += count;
			}
			if (!FlushFileBuffers(file.Get()))
				return discard(Windows::FormatLastError());
			file.Reset();

			// Virus scanners and the search indexer briefly open freshly written files; sharing violations
			// are retried for a short while before giving up.
			for (int attempt = 0;; attempt++)
			{
				if (MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
					return {};
				const DWORD error = GetLastError();
				const bool transient = error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED || error == ERROR_LOCK_VIOLATION;
				if (!transient || attempt == 9)
				{
					DeleteFileW(temporary.c_str());
					return Error("Cannot write '{}': {}", path, Windows::FormatError(error));
				}
				Sleep(25);
			}
		}

	}

	Result<void> FileSystem::WriteBinaryAtomic(const std::filesystem::path& path, std::span<const uint8_t> data)
	{
		return WriteAtomic(path, data, nullptr);
	}

	Result<void> FileSystem::WriteTextAtomicPrivate(const std::filesystem::path& path, std::string_view text)
	{
		OwnerOnlySecurity security;
		if (Result<void> created = security.Create(); created.IsError())
			return Error("Cannot write '{}': {}", path, created.GetError());
		return WriteAtomic(path, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()), security.Get());
	}

	Result<FileLock> FileLock::TryAcquire(const std::filesystem::path& path)
	{
		Windows::ScopedHandle file(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
		if (!file.IsValid())
			return Error("Cannot open the lock file '{}': {}", path, Windows::FormatLastError());

		OVERLAPPED overlapped = {};
		if (!LockFileEx(file.Get(), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &overlapped))
		{
			const DWORD error = GetLastError();
			if (error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING)
				return Error("'{}' is already locked (by another process, or by this one)", path);
			return Error("Cannot lock '{}': {}", path, Windows::FormatError(error));
		}

		FileLock lock;
		lock.m_Handle = reinterpret_cast<NativeHandle>(file.Release());
		return lock;
	}

	void FileLock::Release()
	{
		if (m_Handle == InvalidHandle)
			return;
		// Closing the handle releases the lock.
		CloseHandle(reinterpret_cast<HANDLE>(m_Handle));
		m_Handle = InvalidHandle;
	}

}
