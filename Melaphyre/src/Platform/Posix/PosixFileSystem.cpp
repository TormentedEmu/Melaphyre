#include "mppch.h"
#include "Melaphyre/Core/FileSystem.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/UUID.h"

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(MP_PLATFORM_MACOS)
	#include <mach-o/dyld.h>
#endif

namespace Melaphyre {

	namespace {

		Result<std::filesystem::path> GetHomeDirectory()
		{
			if (std::optional<std::string> home = Platform::GetEnv("HOME"); home && !home->empty())
				return std::filesystem::path(*home);

			const passwd* entry = getpwuid(getuid());
			if (entry && entry->pw_dir && entry->pw_dir[0] != '\0')
				return std::filesystem::path(entry->pw_dir);
			return Error("Cannot determine the home directory: HOME is not set and the user has no password entry");
		}

		// An XDG base directory: $variable when it is an absolute path, else $HOME/fallback.
		Result<std::filesystem::path> GetXdgDirectory(std::string_view variable, const std::filesystem::path& fallback)
		{
			if (std::optional<std::string> value = Platform::GetEnv(variable); value && !value->empty())
			{
				std::filesystem::path directory(*value);
				if (directory.is_absolute())
					return directory;
			}

			Result<std::filesystem::path> home = GetHomeDirectory();
			if (home.IsError())
				return home;
			return *home / fallback;
		}

	}

	Result<std::filesystem::path> FileSystem::GetExecutablePath()
	{
#if defined(MP_PLATFORM_MACOS)
		uint32_t size = 0;
		_NSGetExecutablePath(nullptr, &size);
		std::string buffer(size, '\0');
		if (_NSGetExecutablePath(buffer.data(), &size) != 0)
			return Error("Cannot determine the executable path");
		buffer.resize(std::strlen(buffer.c_str()));

		std::error_code error;
		std::filesystem::path canonical = std::filesystem::canonical(buffer, error);
		if (error)
			return Error("Cannot resolve the executable path '{}': {}", buffer, error.message());
		return canonical;
#else
		std::error_code error;
		std::filesystem::path path = std::filesystem::read_symlink("/proc/self/exe", error);
		if (error)
			return Error("Cannot determine the executable path: {}", error.message());
		return path;
#endif
	}

	Result<std::filesystem::path> FileSystem::GetUserDataDirectory()
	{
#if defined(MP_PLATFORM_MACOS)
		Result<std::filesystem::path> home = GetHomeDirectory();
		if (home.IsError())
			return home;
		return *home / "Library" / "Application Support" / "Melaphyre";
#else
		Result<std::filesystem::path> base = GetXdgDirectory("XDG_DATA_HOME", std::filesystem::path(".local") / "share");
		if (base.IsError())
			return base;
		return *base / "Melaphyre";
#endif
	}

	Result<std::filesystem::path> FileSystem::GetUserLogDirectory()
	{
#if defined(MP_PLATFORM_MACOS)
		Result<std::filesystem::path> home = GetHomeDirectory();
		if (home.IsError())
			return home;
		return *home / "Library" / "Logs" / "Melaphyre";
#else
		Result<std::filesystem::path> base = GetXdgDirectory("XDG_STATE_HOME", std::filesystem::path(".local") / "state");
		if (base.IsError())
			return base;
		return *base / "Melaphyre" / "Logs";
#endif
	}

	namespace {

		// `privateFile`: mode 0600 whatever the file had before; otherwise a replaced file keeps its
		// permissions (a private 0600 file must not become readable).
		Result<void> WriteAtomic(const std::filesystem::path& path, std::span<const uint8_t> data, bool privateFile)
		{
			if (path.empty() || !path.has_filename())
				return Error("Cannot write '{}': not a file path", path);

			// The temporary file lives in the same directory so rename() is atomic.
			std::filesystem::path temporary = path;
			temporary += fmt::format(".{:016x}.tmp", static_cast<uint64_t>(UUID()));

			const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, privateFile ? 0600 : 0644);
			if (fd < 0)
				return Error("Cannot write '{}': {}", path, std::strerror(errno));
			struct stat existing = {};
			if (privateFile)
				fchmod(fd, 0600); // the umask cannot widen it, but be explicit
			else if (stat(path.c_str(), &existing) == 0)
				fchmod(fd, existing.st_mode & 07777);

			auto discard = [&](int error) {
				close(fd);
				unlink(temporary.c_str());
				return Error("Cannot write '{}': {}", path, std::strerror(error));
			};

			size_t written = 0;
			while (written < data.size())
			{
				const ssize_t count = write(fd, data.data() + written, data.size() - written);
				if (count < 0)
				{
					if (errno == EINTR)
						continue;
					return discard(errno);
				}
				written += static_cast<size_t>(count);
			}
#if defined(F_FULLFSYNC)
			// macOS: fsync() does not flush the drive's cache; F_FULLFSYNC does (fall back when the file
			// system does not support it).
			if (fcntl(fd, F_FULLFSYNC) != 0 && fsync(fd) != 0)
				return discard(errno);
#else
			if (fsync(fd) != 0)
				return discard(errno);
#endif
			if (close(fd) != 0)
			{
				const int error = errno;
				unlink(temporary.c_str());
				return Error("Cannot write '{}': {}", path, std::strerror(error));
			}

			if (rename(temporary.c_str(), path.c_str()) != 0)
			{
				const int error = errno;
				unlink(temporary.c_str());
				return Error("Cannot write '{}': {}", path, std::strerror(error));
			}

			// Persist the directory entry too, so the new file survives a power loss.
			const std::filesystem::path directory = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
			const int directoryFd = open(directory.c_str(), O_RDONLY | O_CLOEXEC);
			if (directoryFd >= 0)
			{
				fsync(directoryFd);
				close(directoryFd);
			}
			return {};
		}

	}

	Result<void> FileSystem::WriteBinaryAtomic(const std::filesystem::path& path, std::span<const uint8_t> data)
	{
		return WriteAtomic(path, data, false);
	}

	Result<void> FileSystem::WriteTextAtomicPrivate(const std::filesystem::path& path, std::string_view text)
	{
		return WriteAtomic(path, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()), true);
	}

	Result<FileLock> FileLock::TryAcquire(const std::filesystem::path& path)
	{
		const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
		if (fd < 0)
			return Error("Cannot open the lock file '{}': {}", path, std::strerror(errno));
		// flock() locks belong to the open file description, so a second TryAcquire() in this process
		// (another open()) conflicts like another process would.
		if (flock(fd, LOCK_EX | LOCK_NB) != 0)
		{
			const int error = errno;
			close(fd);
			if (error == EWOULDBLOCK)
				return Error("'{}' is already locked (by another process, or by this one)", path);
			return Error("Cannot lock '{}': {}", path, std::strerror(error));
		}

		FileLock lock;
		lock.m_Handle = static_cast<NativeHandle>(fd);
		return lock;
	}

	void FileLock::Release()
	{
		if (m_Handle == InvalidHandle)
			return;
		// Closing the descriptor releases the lock.
		close(static_cast<int>(m_Handle));
		m_Handle = InvalidHandle;
	}

}
