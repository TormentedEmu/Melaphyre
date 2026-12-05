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
#include <time.h>
#include <unistd.h>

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
