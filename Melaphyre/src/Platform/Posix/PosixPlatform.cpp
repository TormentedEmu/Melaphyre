#include "mppch.h"
#include "Melaphyre/Core/Platform.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/StringUtils.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <pwd.h>
#include <time.h>
#include <unistd.h>
#include <vector>

#if defined(MP_PLATFORM_MACOS)
	#include <sys/sysctl.h>
	#include <sys/types.h>
#endif

namespace Melaphyre {

	namespace {

		bool IsValidEnvironmentName(std::string_view name)
		{
			return !name.empty() && name.find('=') == std::string_view::npos && name.find('\0') == std::string_view::npos;
		}

		bool HasAllowedURLScheme(std::string_view url)
		{
			for (std::string_view scheme : { std::string_view("http://"), std::string_view("https://"), std::string_view("mailto:") })
			{
				if (url.size() > scheme.size() && StringUtils::EqualsIgnoreCase(url.substr(0, scheme.size()), scheme))
					return true;
			}
			return false;
		}

		// The desktop's "open" command: open(1) on macOS, xdg-open(1) on Linux.
		Result<void> OpenWithDesktop(const std::vector<std::string>& arguments)
		{
#if defined(MP_PLATFORM_MACOS)
			const char* opener = "open";
#else
			const char* opener = "xdg-open";
#endif
			Result<ProcessID> spawned = Process::Spawn(opener, arguments);
			if (spawned.IsError())
				return Error(spawned.GetError());
			return {};
		}

#if !defined(MP_PLATFORM_MACOS)
		// A folder named in xdg-user-dirs' user-dirs.dirs ($XDG_CONFIG_HOME, else ~/.config), whose lines
		// read XDG_DESKTOP_DIR="$HOME/Schreibtisch". Values are "$HOME/..." or absolute paths.
		std::optional<std::filesystem::path> ReadXdgUserDirectory(const std::filesystem::path& home, std::string_view key)
		{
			std::filesystem::path config = home / ".config";
			if (const std::optional<std::string> variable = Platform::GetEnv("XDG_CONFIG_HOME"); variable && !variable->empty() && FileSystem::FromUTF8(*variable).is_absolute())
				config = FileSystem::FromUTF8(*variable);
			const Result<std::string> text = FileSystem::ReadText(config / "user-dirs.dirs");
			if (text.IsError())
				return std::nullopt;
			std::string_view rest = *text;
			while (!rest.empty())
			{
				const size_t end = rest.find('\n');
				std::string_view line = rest.substr(0, end);
				rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
				while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
					line.remove_prefix(1);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
					line.remove_suffix(1);
				if (!line.starts_with(key) || line.size() <= key.size() || line[key.size()] != '=')
					continue;
				std::string_view value = line.substr(key.size() + 1);
				if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
					value = value.substr(1, value.size() - 2);
				constexpr std::string_view HomeVariable = "$HOME";
				if (value.starts_with(HomeVariable) && (value.size() == HomeVariable.size() || value[HomeVariable.size()] == '/'))
				{
					std::string_view relative = value.substr(HomeVariable.size());
					while (!relative.empty() && relative.front() == '/')
						relative.remove_prefix(1);
					if (relative.empty())
						return home;
					return home / FileSystem::FromUTF8(relative);
				}
				if (value.starts_with('/'))
					return FileSystem::FromUTF8(value);
				return std::nullopt;
			}
			return std::nullopt;
		}
#endif

	}

	uint64_t Platform::GetTimeNanoseconds()
	{
		timespec now = {};
		clock_gettime(CLOCK_MONOTONIC, &now);
		return static_cast<uint64_t>(now.tv_sec) * 1'000'000'000ull + static_cast<uint64_t>(now.tv_nsec);
	}

	void Platform::SleepUntil(uint64_t deadline)
	{
		// GetTimeNanoseconds() is CLOCK_MONOTONIC; the kernel's timers are precise to microseconds.
		while (true)
		{
			const uint64_t now = GetTimeNanoseconds();
			if (now >= deadline)
				return;
#if defined(MP_PLATFORM_MACOS)
			// No clock_nanosleep on macOS: sleep for the remaining time.
			const uint64_t remaining = deadline - now;
			timespec duration = {};
			duration.tv_sec = static_cast<time_t>(remaining / 1'000'000'000ull);
			duration.tv_nsec = static_cast<long>(remaining % 1'000'000'000ull);
			nanosleep(&duration, nullptr); // interrupted by a signal: the loop sleeps again
#else
			timespec target = {};
			target.tv_sec = static_cast<time_t>(deadline / 1'000'000'000ull);
			target.tv_nsec = static_cast<long>(deadline % 1'000'000'000ull);
			clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &target, nullptr); // EINTR: the loop sleeps again
#endif
		}
	}

	std::optional<std::string> Platform::GetEnv(std::string_view name)
	{
		if (!IsValidEnvironmentName(name))
			return std::nullopt;
		const char* value = std::getenv(std::string(name).c_str());
		if (!value)
			return std::nullopt;
		return std::string(value);
	}

	Result<void> Platform::SetEnv(std::string_view name, std::string_view value)
	{
		if (!IsValidEnvironmentName(name))
			return Error("Invalid environment variable name '{}'", name);
		if (value.find('\0') != std::string_view::npos)
			return Error("The value of environment variable '{}' contains a null character", name);
		if (setenv(std::string(name).c_str(), std::string(value).c_str(), 1) != 0)
			return Error("Cannot set environment variable '{}': {}", name, std::strerror(errno));
		return {};
	}

	Result<void> Platform::UnsetEnv(std::string_view name)
	{
		if (!IsValidEnvironmentName(name))
			return Error("Invalid environment variable name '{}'", name);
		if (unsetenv(std::string(name).c_str()) != 0)
			return Error("Cannot unset environment variable '{}': {}", name, std::strerror(errno));
		return {};
	}

	Result<void> Platform::OpenURL(std::string_view url)
	{
		if (!HasAllowedURLScheme(url))
			return Error("Refusing to open '{}': only http, https and mailto URLs are allowed", url);
		return OpenWithDesktop({ std::string(url) });
	}

	Result<void> Platform::RevealInFileBrowser(const std::filesystem::path& path)
	{
		std::error_code error;
		if (!std::filesystem::exists(path, error))
			return Error("Cannot reveal '{}': it does not exist", path);
		// Absolute paths: a relative file has no parent directory, and a leading '-' would be taken
		// for an option by open(1) and xdg-open(1).
		const std::filesystem::path absolute = std::filesystem::absolute(path, error);
		if (error)
			return Error("Cannot reveal '{}': {}", path, error.message());
#if defined(MP_PLATFORM_MACOS)
		return OpenWithDesktop({ "-R", FileSystem::ToUTF8(absolute) });
#else
		// xdg-open cannot select a file; open the directory that contains it.
		const std::filesystem::path directory = std::filesystem::is_directory(absolute, error) ? absolute : absolute.parent_path();
		return OpenWithDesktop({ FileSystem::ToUTF8(directory) });
#endif
	}

	Result<void> Platform::OpenForEditing(const std::filesystem::path& file)
	{
		std::error_code error;
		if (!std::filesystem::is_regular_file(file, error))
			return Error("Cannot open '{}': it is not a file", file);
		// An absolute path: a leading '-' would be taken for an option by open(1) and xdg-open(1).
		const std::filesystem::path absolute = std::filesystem::absolute(file, error);
		if (error)
			return Error("Cannot open '{}': {}", file, error.message());
#if defined(MP_PLATFORM_MACOS)
		// -t: the default text editor, whatever program the file's type is associated with.
		return OpenWithDesktop({ "-t", FileSystem::ToUTF8(absolute) });
#else
		// xdg-open has no edit action. Desktops open text files in an editor, but a type associated
		// with an interpreter would run: callers only pass text files they know (scripts).
		return OpenWithDesktop({ FileSystem::ToUTF8(absolute) });
#endif
	}

	Result<std::filesystem::path> Platform::GetHomeDirectory()
	{
		if (const std::optional<std::string> home = Platform::GetEnv("HOME"); home && !home->empty())
			return std::filesystem::path(*home);

		// getpwuid_r: getpwuid() answers in a static buffer that another thread may overwrite.
		const long suggested = sysconf(_SC_GETPW_R_SIZE_MAX);
		std::vector<char> buffer(suggested > 0 ? static_cast<size_t>(suggested) : 16384);
		passwd entry = {};
		passwd* found = nullptr;
		int result = getpwuid_r(getuid(), &entry, buffer.data(), buffer.size(), &found);
		while (result == ERANGE && buffer.size() < (size_t(1) << 20))
		{
			buffer.resize(buffer.size() * 2);
			result = getpwuid_r(getuid(), &entry, buffer.data(), buffer.size(), &found);
		}
		if (result == 0 && found && found->pw_dir && found->pw_dir[0] != '\0')
			return std::filesystem::path(found->pw_dir);
		return Error("Cannot determine the home directory: HOME is not set and the user has no password entry");
	}

	Result<std::filesystem::path> Platform::GetDesktopDirectory()
	{
		Result<std::filesystem::path> home = Platform::GetHomeDirectory();
		if (home.IsError())
			return home;
#if !defined(MP_PLATFORM_MACOS)
		if (std::optional<std::filesystem::path> desktop = ReadXdgUserDirectory(*home, "XDG_DESKTOP_DIR"))
			return *desktop;
#endif
		return *home / "Desktop";
	}

	std::vector<std::filesystem::path> Platform::GetFileSystemRoots()
	{
		return { std::filesystem::path("/") };
	}

	bool Platform::IsDebuggerAttached()
	{
#if defined(MP_PLATFORM_MACOS)
		int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(getpid()) };
		kinfo_proc info = {};
		size_t size = sizeof(info);
		if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0)
			return false;
		return (info.kp_proc.p_flag & P_TRACED) != 0;
#else
		std::ifstream status("/proc/self/status");
		std::string line;
		while (std::getline(status, line))
		{
			constexpr std::string_view prefix = "TracerPid:";
			if (line.compare(0, prefix.size(), prefix) == 0)
				return std::strtol(line.c_str() + prefix.size(), nullptr, 10) != 0;
		}
		return false;
#endif
	}

	void Platform::DisableErrorDialogs()
	{
		// POSIX C runtimes report failed assertions on stderr and never show dialogs.
	}

	void Platform::Abort()
	{
		std::signal(SIGABRT, SIG_DFL);
		std::abort();
	}

	Result<Platform::SharedLibraryHandle> Platform::LoadSharedLibrary(const std::filesystem::path& path)
	{
		if (path.empty())
			return Error("Cannot load a shared library: no path was given");

		std::filesystem::path resolved = path;
		if (path.has_parent_path())
		{
			std::error_code error;
			resolved = std::filesystem::absolute(path, error);
			if (error)
				return Error("Cannot load '{}': {}", path, error.message());
		}
		// dlerror() reports the last failure of this thread; clear any older one first.
		dlerror();
		void* library = dlopen(resolved.c_str(), RTLD_NOW | RTLD_LOCAL);
		if (!library)
		{
			const char* reason = dlerror();
			return Error("Cannot load '{}': {}", path, reason ? reason : "unknown error");
		}
		return library;
	}

	void* Platform::GetSymbol(SharedLibraryHandle library, const char* name)
	{
		if (!library || !name)
			return nullptr;
		return dlsym(library, name);
	}

	void Platform::FreeSharedLibrary(SharedLibraryHandle library)
	{
		if (library)
			dlclose(library);
	}

	Result<void> Platform::GetSecureRandomBytes(std::span<uint8_t> bytes)
	{
#if defined(MP_PLATFORM_MACOS)
		arc4random_buf(bytes.data(), bytes.size());
		return {};
#else
		// getentropy() returns at most 256 bytes per call.
		while (!bytes.empty())
		{
			const size_t chunk = std::min<size_t>(bytes.size(), 256);
			if (getentropy(bytes.data(), chunk) != 0)
				return Error("The system random number generator failed: {}", std::strerror(errno));
			bytes = bytes.subspan(chunk);
		}
		return {};
#endif
	}

	void Platform::SetBinaryStandardStreams()
	{
		// POSIX streams never translate line endings.
	}

	void Platform::EnableUTF8ConsoleOutput()
	{
		// Terminals take UTF-8 from the locale; nothing to switch.
	}

}
