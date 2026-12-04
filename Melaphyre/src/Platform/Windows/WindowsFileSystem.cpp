#include "mppch.h"
#include "Melaphyre/Core/FileSystem.h"

#include "Melaphyre/Core/UUID.h"
#include "Platform/Windows/WindowsUtils.h"

#include <Windows.h>
#include <ShlObj.h>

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

	Result<void> FileSystem::WriteBinaryAtomic(const std::filesystem::path& path, std::span<const uint8_t> data)
	{
		if (path.empty() || !path.has_filename())
			return Error("Cannot write '{}': not a file path", path);

		// The temporary file lives in the same directory so the final rename never crosses volumes.
		std::filesystem::path temporary = path;
		temporary += fmt::format(".{:016x}.tmp", static_cast<uint64_t>(UUID())); // ASCII only

		Windows::ScopedHandle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)); // NORMAL: attributes survive the rename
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
