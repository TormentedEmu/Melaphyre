#include "mppch.h"
#include "Melaphyre/Core/Platform.h"

#include "Melaphyre/Core/StringUtils.h"
#include "Platform/Windows/WindowsUtils.h"

#include <Windows.h>
#include <ShlObj.h>
#include <shellapi.h>

#include <bcrypt.h>
#include <crtdbg.h>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <io.h>

namespace Melaphyre {

	namespace {

		// Initializes COM on the calling thread for the duration of a shell call.
		class ScopedComInitialization
		{
		public:
			ScopedComInitialization()
				: m_Result(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))
			{
			}

			~ScopedComInitialization()
			{
				// RPC_E_CHANGED_MODE: the thread already uses another apartment model, which works
				// for these calls too, and must not be uninitialized by us.
				if (SUCCEEDED(m_Result))
					CoUninitialize();
			}

			ScopedComInitialization(const ScopedComInitialization&) = delete;
			ScopedComInitialization& operator=(const ScopedComInitialization&) = delete;
		private:
			HRESULT m_Result;
		};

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

	}

	uint64_t Platform::GetTimeNanoseconds()
	{
		static const uint64_t s_Frequency = [] {
			LARGE_INTEGER frequency;
			QueryPerformanceFrequency(&frequency);
			return static_cast<uint64_t>(frequency.QuadPart);
		}();

		LARGE_INTEGER counter;
		QueryPerformanceCounter(&counter);
		const uint64_t ticks = static_cast<uint64_t>(counter.QuadPart);
		// Whole seconds and the remainder separately, so the multiplication cannot overflow.
		return (ticks / s_Frequency) * 1'000'000'000ull + (ticks % s_Frequency) * 1'000'000'000ull / s_Frequency;
	}

	void Platform::SleepUntil(uint64_t deadline)
	{
		// Waking from a timer takes up to a few hundred microseconds: the rest is spun.
		constexpr uint64_t SpinNanoseconds = 500'000;
		// Sleep() follows the system timer (15.6 ms unless a process raised its resolution).
		constexpr uint64_t SystemTickNanoseconds = 16'000'000;
		// A high-resolution waitable timer (Windows 10 1803+) wakes within about half a millisecond. One
		// per thread, closed when the thread ends.
		thread_local const Windows::ScopedHandle s_Timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));

		while (true)
		{
			const uint64_t now = GetTimeNanoseconds();
			if (now >= deadline)
				return;
			const uint64_t remaining = deadline - now;
			if (remaining <= SpinNanoseconds)
			{
				YieldProcessor();
				continue;
			}

			const uint64_t wait = remaining - SpinNanoseconds;
			if (s_Timer.IsValid())
			{
				LARGE_INTEGER dueTime;
				dueTime.QuadPart = -static_cast<LONGLONG>(wait / 100); // relative, in 100 ns units
				if (SetWaitableTimerEx(s_Timer.Get(), &dueTime, 0, nullptr, nullptr, nullptr, 0))
				{
					WaitForSingleObject(s_Timer.Get(), INFINITE);
					continue;
				}
			}
			// Without the timer: sleep while more than a system tick remains, then give the time slice away.
			if (wait > SystemTickNanoseconds)
				Sleep(static_cast<DWORD>((wait - SystemTickNanoseconds) / 1'000'000));
			else
				SwitchToThread();
		}
	}

	std::optional<std::string> Platform::GetEnv(std::string_view name)
	{
		if (!IsValidEnvironmentName(name))
			return std::nullopt;

		const std::wstring wideName = Unicode::ToWide(name);
		std::wstring value(64, L'\0');
		while (true)
		{
			SetLastError(ERROR_SUCCESS);
			const DWORD length = GetEnvironmentVariableW(wideName.c_str(), value.data(), static_cast<DWORD>(value.size()));
			if (length == 0)
			{
				if (GetLastError() == ERROR_ENVVAR_NOT_FOUND)
					return std::nullopt;
				return std::string();
			}
			if (length < value.size())
			{
				value.resize(length);
				return Unicode::ToUTF8(value);
			}
			// Too small: `length` is the required size including the terminator.
			value.resize(length);
		}
	}

	Result<void> Platform::SetEnv(std::string_view name, std::string_view value)
	{
		if (!IsValidEnvironmentName(name))
			return Error("Invalid environment variable name '{}'", name);
		if (value.find('\0') != std::string_view::npos)
			return Error("The value of environment variable '{}' contains a null character", name);

		const std::wstring wideName = Unicode::ToWide(name);
		const std::wstring wideValue = Unicode::ToWide(value);
		// _wputenv_s keeps the C runtime's copy of the environment (getenv) in sync with the process
		// environment; it cannot represent empty values, which SetEnvironmentVariableW then sets.
		if (!wideValue.empty())
		{
			if (const errno_t error = _wputenv_s(wideName.c_str(), wideValue.c_str()); error != 0)
				return Error("Cannot set environment variable '{}': {}", name, std::generic_category().message(error));
			return {};
		}

		// Drop any previous value from the C runtime's copy first, so getenv() is not left stale.
		_wputenv_s(wideName.c_str(), L"");
		if (SetEnvironmentVariableW(wideName.c_str(), L"") == FALSE)
			return Error("Cannot set environment variable '{}': {}", name, Windows::FormatLastError());
		return {};
	}

	Result<void> Platform::UnsetEnv(std::string_view name)
	{
		if (!IsValidEnvironmentName(name))
			return Error("Invalid environment variable name '{}'", name);

		const std::wstring wideName = Unicode::ToWide(name);
		if (const errno_t error = _wputenv_s(wideName.c_str(), L""); error != 0)
			return Error("Cannot remove environment variable '{}': {}", name, std::generic_category().message(error));
		// An empty value set by SetEnv() exists only in the process environment.
		if (SetEnvironmentVariableW(wideName.c_str(), nullptr) == FALSE && GetLastError() != ERROR_ENVVAR_NOT_FOUND)
			return Error("Cannot remove environment variable '{}': {}", name, Windows::FormatLastError());
		return {};
	}

	Result<void> Platform::OpenURL(std::string_view url)
	{
		// Only web and mail links: the shell would also "open" (run) programs and documents.
		if (!HasAllowedURLScheme(url))
			return Error("Refusing to open '{}': only http, https and mailto URLs are allowed", url);

		ScopedComInitialization com;
		const std::wstring wideURL = Unicode::ToWide(url);
		const HINSTANCE result = ShellExecuteW(nullptr, L"open", wideURL.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
		// ShellExecuteW returns a value greater than 32 on success.
		if (reinterpret_cast<INT_PTR>(result) <= 32)
			return Error("Cannot open '{}': {}", url, Windows::FormatLastError());
		return {};
	}

	Result<void> Platform::RevealInFileBrowser(const std::filesystem::path& path)
	{
		std::error_code error;
		const std::filesystem::path absolutePath = std::filesystem::absolute(path, error);
		if (error || !std::filesystem::exists(absolutePath, error))
			return Error("Cannot reveal '{}': it does not exist", path);

		ScopedComInitialization com;
		PIDLIST_ABSOLUTE item = ILCreateFromPathW(absolutePath.c_str());
		if (!item)
			return Error("Cannot reveal '{}': the shell does not recognize the path", path);

		const HRESULT result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
		ILFree(item);
		if (FAILED(result))
			return Error("Cannot reveal '{}': {}", path, Windows::FormatError(static_cast<DWORD>(result)));
		return {};
	}

	Result<void> Platform::OpenForEditing(const std::filesystem::path& file)
	{
		std::error_code error;
		const std::filesystem::path absolutePath = std::filesystem::absolute(file, error);
		if (error || !std::filesystem::is_regular_file(absolutePath, error))
			return Error("Cannot open '{}': it is not a file", file);

		// The "edit" verb only: "open" runs a file whose type is associated with an interpreter. No
		// "Open with" dialog, and the call returns once the shell has handled it.
		ScopedComInitialization com;
		const std::filesystem::path directory = absolutePath.parent_path();
		SHELLEXECUTEINFOW execute = {};
		execute.cbSize = sizeof(execute);
		execute.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
		execute.lpVerb = L"edit";
		execute.lpFile = absolutePath.c_str();
		execute.lpDirectory = directory.c_str();
		execute.nShow = SW_SHOWNORMAL;
		if (ShellExecuteExW(&execute))
			return {};
		const std::string editFailure = Windows::FormatLastError();

		// Most types have no "edit" verb: Notepad shows any file as text and never runs it.
		wchar_t systemDirectory[MAX_PATH] = {};
		const UINT length = GetSystemDirectoryW(systemDirectory, MAX_PATH);
		if (length == 0 || length >= MAX_PATH)
			return Error("Cannot open '{}' for editing: {}", file, editFailure);
		const std::filesystem::path notepad = std::filesystem::path(systemDirectory) / L"notepad.exe";
		if (Result<ProcessID> started = Process::Spawn(notepad, { Unicode::ToUTF8(absolutePath.native()) }); started.IsError())
			return Error("Cannot open '{}' for editing: {} (and the edit verb: {})", file, started.GetError(), editFailure);
		return {};
	}

	namespace {

		// A known folder's path (SHGetKnownFolderPath); `what` names it in the error.
		Result<std::filesystem::path> GetKnownFolder(REFKNOWNFOLDERID id, std::string_view what)
		{
			PWSTR folder = nullptr;
			const HRESULT result = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &folder);
			if (FAILED(result) || !folder)
			{
				if (folder)
					CoTaskMemFree(folder);
				return Error("Cannot locate the {} folder: {}", what, Windows::FormatError(static_cast<DWORD>(result)));
			}
			std::filesystem::path directory(folder);
			CoTaskMemFree(folder);
			return directory;
		}

	}

	Result<std::filesystem::path> Platform::GetHomeDirectory()
	{
		Result<std::filesystem::path> profile = GetKnownFolder(FOLDERID_Profile, "user's home");
		if (profile.IsOk())
			return profile;
		// The shell cannot answer (a service account without a loaded profile): the environment may.
		if (const std::optional<std::string> variable = Platform::GetEnv("USERPROFILE"); variable && !variable->empty())
			return std::filesystem::path(Unicode::ToWide(*variable));
		return profile;
	}

	Result<std::filesystem::path> Platform::GetDesktopDirectory()
	{
		return GetKnownFolder(FOLDERID_Desktop, "desktop");
	}

	std::vector<std::filesystem::path> Platform::GetFileSystemRoots()
	{
		// The drive bitmask comes from the system's drive table: no drive is accessed.
		const DWORD drives = GetLogicalDrives();
		std::vector<std::filesystem::path> roots;
		for (DWORD index = 0; index < 26; index++)
		{
			if ((drives & (DWORD(1) << index)) == 0)
				continue;
			const wchar_t root[] = { static_cast<wchar_t>(L'A' + index), L':', L'\\', L'\0' };
			roots.emplace_back(root);
		}
		return roots;
	}

	bool Platform::IsDebuggerAttached()
	{
		return IsDebuggerPresent() != FALSE;
	}

	void Platform::DisableErrorDialogs()
	{
		if (IsDebuggerAttached())
			return;

		// Debug CRTs show a modal "Assertion failed" dialog for assert() by default.
		_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
		_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
		_CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
		_CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
		_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
		SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	}

	Result<void> Platform::GetSecureRandomBytes(std::span<uint8_t> bytes)
	{
		while (!bytes.empty())
		{
			const ULONG chunk = static_cast<ULONG>(std::min<size_t>(bytes.size(), 1u << 20));
			const NTSTATUS status = BCryptGenRandom(nullptr, bytes.data(), chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
			if (!BCRYPT_SUCCESS(status))
				return Error("The system random number generator failed (NTSTATUS 0x{:08x})", static_cast<uint32_t>(status));
			bytes = bytes.subspan(chunk);
		}
		return {};
	}

	void Platform::SetBinaryStandardStreams()
	{
		_setmode(_fileno(stdin), _O_BINARY);
		_setmode(_fileno(stdout), _O_BINARY);
	}

	namespace {

		UINT s_PreviousConsoleOutputCP = 0;

		void RestoreConsoleOutputCP()
		{
			if (s_PreviousConsoleOutputCP != 0)
				SetConsoleOutputCP(s_PreviousConsoleOutputCP);
		}

	}

	void Platform::EnableUTF8ConsoleOutput()
	{
		// The code page belongs to the console shared with the parent shell: put it back at exit.
		// Without a console (redirected output) GetConsoleOutputCP() is 0 and nothing changes.
		const UINT previous = GetConsoleOutputCP();
		if (previous == 0 || previous == CP_UTF8 || s_PreviousConsoleOutputCP != 0)
			return;
		if (SetConsoleOutputCP(CP_UTF8))
		{
			s_PreviousConsoleOutputCP = previous;
			std::atexit(RestoreConsoleOutputCP);
		}
	}

	void Platform::Abort()
	{
		// No "abort() has been called" message box and no Windows Error Reporting dialog: the
		// reason has been logged, and automated runs must never hang on UI.
		_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
		std::abort();
	}

	Result<Platform::SharedLibraryHandle> Platform::LoadSharedLibrary(const std::filesystem::path& path)
	{
		if (path.empty())
			return Error("Cannot load a shared library: no path was given");

		HMODULE library = nullptr;
		if (path.has_parent_path())
		{
			// LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR needs an absolute path.
			std::error_code error;
			const std::filesystem::path absolutePath = std::filesystem::absolute(path, error);
			if (error)
				return Error("Cannot load '{}': {}", path, error.message());
			library = LoadLibraryExW(absolutePath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
		}
		else
		{
			library = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
		}
		if (!library)
			return Error("Cannot load '{}': {}", path, Windows::FormatLastError());
		return static_cast<SharedLibraryHandle>(library);
	}

	void* Platform::GetSymbol(SharedLibraryHandle library, const char* name)
	{
		if (!library || !name)
			return nullptr;
		return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name));
	}

	void Platform::FreeSharedLibrary(SharedLibraryHandle library)
	{
		if (library)
			FreeLibrary(static_cast<HMODULE>(library));
	}

}
