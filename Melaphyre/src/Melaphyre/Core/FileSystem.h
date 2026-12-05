#pragma once

#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Melaphyre {

	// File and directory access. Paths are std::filesystem::path; text is UTF-8. Every failure is
	// returned as an error that names the path and the reason.
	class FileSystem
	{
	public:
		// Reads a whole file. ReadText() removes a leading UTF-8 byte order mark.
		static Result<std::string> ReadText(const std::filesystem::path& path);
		static Result<ScopedBuffer> ReadBinary(const std::filesystem::path& path);

		// Writes a whole file in place, replacing an existing one. The parent directory must exist.
		static Result<void> WriteText(const std::filesystem::path& path, std::string_view text);
		static Result<void> WriteBinary(const std::filesystem::path& path, std::span<const uint8_t> data);

		// Writes a temporary file next to `path`, flushes it to disk and renames it over `path`:
		// readers see either the complete old or the complete new file, never a partial one. Use
		// these for every user-visible document (scenes, prefabs, project and meta files).
		static Result<void> WriteTextAtomic(const std::filesystem::path& path, std::string_view text);
		static Result<void> WriteBinaryAtomic(const std::filesystem::path& path, std::span<const uint8_t> data);
		// WriteTextAtomic() for secrets (the editor's session token): only the current user may read
		// or write the file (mode 0600; on Windows a protected DACL that grants the user alone).
		static Result<void> WriteTextAtomicPrivate(const std::filesystem::path& path, std::string_view text);

		static bool Exists(const std::filesystem::path& path);
		static bool IsDirectory(const std::filesystem::path& path);
		// Creates `path` and any missing parents; succeeds when the directory already exists.
		static Result<void> CreateDirectories(const std::filesystem::path& path);

		// The running executable and its directory.
		static Result<std::filesystem::path> GetExecutablePath();
		static Result<std::filesystem::path> GetExecutableDirectory();
		// Per-user directory for engine data: %LOCALAPPDATA%\Melaphyre on Windows,
		// $XDG_DATA_HOME/Melaphyre (default ~/.local/share/Melaphyre) on Linux,
		// ~/Library/Application Support/Melaphyre on macOS. It is not created.
		static Result<std::filesystem::path> GetUserDataDirectory();
		// Per-user directory for log files: %LOCALAPPDATA%\Melaphyre\Logs on Windows,
		// $XDG_STATE_HOME/Melaphyre/Logs (default ~/.local/state/Melaphyre/Logs) on Linux,
		// ~/Library/Logs/Melaphyre on macOS. It is not created.
		static Result<std::filesystem::path> GetUserLogDirectory();
		// The engine resources: <executable directory>/Resources, or the directory named by the
		// MELAPHYRE_RESOURCES environment variable when it is set and not empty.
		static Result<std::filesystem::path> GetResourcesDirectory();

		// UTF-8 conversions that do not depend on the system code page.
		static std::string ToUTF8(const std::filesystem::path& path);
		static std::filesystem::path FromUTF8(std::string_view text);
	};

}
