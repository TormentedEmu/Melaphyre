#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Operating-system services. Declared here, implemented in src/Platform/Windows and
// src/Platform/Posix (Linux and macOS); engine code never includes OS headers itself.
//
// Function names avoid identifiers that <Windows.h> redefines as macros (GetEnvironmentVariable,
// SendMessage, CreateDirectory, ...), which would silently rename them in Windows translation units.

namespace Melaphyre {

	using ProcessID = uint32_t;

	namespace Platform {

		// Monotonic, high-resolution clock with an arbitrary epoch.
		uint64_t GetTimeNanoseconds();
		// The same clock in seconds.
		double GetTime();
		// Blocks the calling thread until GetTimeNanoseconds() reaches `deadline` (returns at once when
		// it has passed). Precise to well under a millisecond (a frame limiter's needs): it sleeps on a
		// high-resolution timer and spins only for the last fraction of a millisecond.
		void SleepUntil(uint64_t deadline);

		// Environment variables (names and values are UTF-8). Not thread-safe with respect to other
		// threads reading the environment: change it on the main thread, for example at startup.
		std::optional<std::string> GetEnv(std::string_view name);
		Result<void> SetEnv(std::string_view name, std::string_view value);
		Result<void> UnsetEnv(std::string_view name);

		// Opens an http, https or mailto URL with the user's default handler.
		Result<void> OpenURL(std::string_view url);
		// Shows a file or directory in the system file browser (selected where the system supports it).
		Result<void> RevealInFileBrowser(const std::filesystem::path& path);
		// Opens an existing file for editing, never with the shell's "open" verb (which runs a file whose
		// type is associated with an interpreter): the "edit" verb on Windows, else Notepad; the default
		// text editor on macOS (open -t). xdg-open(1) elsewhere has no edit action: desktops open text in
		// an editor, but an interpreter associated with the type would run it, so pass text files the
		// caller knows (the editor opens scripts). Programs start directly, no shell parses the path.
		Result<void> OpenForEditing(const std::filesystem::path& file);

		// The user's home folder: the profile folder on Windows; $HOME, else the user's password
		// entry, elsewhere.
		Result<std::filesystem::path> GetHomeDirectory();
		// The user's desktop folder: the Desktop known folder on Windows (it may be redirected, to
		// OneDrive for example); XDG_DESKTOP_DIR from user-dirs.dirs (localized or moved), else
		// ~/Desktop, on Linux; ~/Desktop on macOS. It may not exist.
		Result<std::filesystem::path> GetDesktopDirectory();
		// The roots of the file systems: the drive letters in use on Windows ("C:\"), "/" elsewhere
		// (mounted volumes are folders below it). Answered without touching the drives, so an offline
		// network drive cannot block the caller.
		std::vector<std::filesystem::path> GetFileSystemRoots();

		bool IsDebuggerAttached();
		// Unless a debugger is attached, routes C runtime assertion and error reports (the assert()
		// of vendored libraries) to stderr and turns off system error dialogs, so a failure in an
		// automated run terminates the process instead of waiting on a message box. Call it once at
		// startup.
		void DisableErrorDialogs();

		// Clamps a timeout to [0, 24 h] so deadline arithmetic (now + timeout) cannot overflow.
		inline std::chrono::milliseconds ClampTimeout(std::chrono::milliseconds timeout)
		{
			return std::clamp(timeout, std::chrono::milliseconds(0), std::chrono::milliseconds(24ll * 60 * 60 * 1000));
		}
		// Terminates the process immediately with an abnormal exit status, without showing any
		// dialog. Used after fatal errors (failed assertions, std::terminate) have been logged.
		[[noreturn]] void Abort();

		// A loaded shared library (DLL, .so, .dylib); null is no library.
		using SharedLibraryHandle = void*;

		// Loads a shared library. A path with a directory is made absolute; a bare file name is searched
		// for where the system looks for libraries (Windows: the application's directory and the system
		// directories, never the current directory or PATH). Windows resolves the library's own
		// dependencies in its directory and the system directories; POSIX binds every symbol at load
		// time (RTLD_NOW) and keeps them private (RTLD_LOCAL).
		Result<SharedLibraryHandle> LoadSharedLibrary(const std::filesystem::path& path);
		// The address of an exported function or variable; null when the library has no such symbol.
		void* GetSymbol(SharedLibraryHandle library, const char* name);
		// Releases a library loaded with LoadSharedLibrary (the system unloads it with the last reference).
		void FreeSharedLibrary(SharedLibraryHandle library);

		// Fills `bytes` from the operating system's cryptographically secure random generator
		// (BCryptGenRandom, getentropy/arc4random_buf). For secrets such as the editor's session token.
		Result<void> GetSecureRandomBytes(std::span<uint8_t> bytes);

		// Switches stdin and stdout to binary mode, so protocols on the standard streams (the MCP
		// server) see "\n" unchanged and a 0x1A byte is not taken for the end of input on Windows.
		// No effect on other systems.
		void SetBinaryStandardStreams();
		// Makes the console print UTF-8 output correctly (the console output code page on Windows).
		// No effect on other systems.
		void EnableUTF8ConsoleOutput();

	}

	struct ProcessResult
	{
		int ExitCode = -1;    // 128 + signal number when a POSIX process was killed by a signal
		std::string StdOut;   // everything the process wrote to stdout
		std::string StdErr;   // everything the process wrote to stderr
		bool TimedOut = false; // the process was terminated because it exceeded the timeout
	};

	struct ProcessRunOptions
	{
		std::filesystem::path WorkingDirectory; // empty: this process's working directory
		std::optional<std::chrono::milliseconds> Timeout;
		// Written to the child's stdin, which is then closed (empty: stdin is empty). The child may
		// exit without reading it all; the rest is discarded.
		std::string StandardInput;
		// Keep at most this many bytes of stdout and of stderr each (0: everything). The rest is still
		// read, so the child never blocks on a full pipe, and discarded.
		size_t MaxOutputBytes = 0;
		// Windows only: the most memory the child (and every process it starts) may commit; allocations
		// beyond it fail (0: no limit). Committed memory, not reserved address space, so programs that
		// reserve large ranges (LLVM) are unaffected. Other systems ignore it: rlimits cannot be set for
		// a posix_spawn child, and RLIMIT_AS counts reservations.
		uint64_t MaxMemoryBytes = 0;
	};

	struct ProcessSpawnOptions
	{
		std::filesystem::path WorkingDirectory; // empty: this process's working directory
		// stdout and stderr go to this file (created or truncated); empty: the null device.
		std::filesystem::path OutputFile;
	};

	class Process
	{
	public:
		// Runs `executable` with `arguments` and waits for it to exit, capturing stdout and stderr.
		// Arguments are passed verbatim (no shell is involved, so quotes, spaces and wildcards have
		// no special meaning). `executable` is a path, or a bare name searched for on PATH.
		// stdin is empty. Processes the child starts that still run when it exits are terminated,
		// as they would otherwise hold the output pipes open. On timeout the process (and the
		// processes it started) is terminated and TimedOut is set. A non-zero exit code is not an
		// error; failing to start the process is.
		static Result<ProcessResult> Run(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory = {}, std::optional<std::chrono::milliseconds> timeout = std::nullopt);
		// Run() with input for the child's stdin.
		static Result<ProcessResult> Run(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const ProcessRunOptions& options);

		// Starts `executable` detached from this process (own session or process group, stdio
		// redirected to the null device) and returns its process ID without waiting.
		static Result<ProcessID> Spawn(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory = {});
		// Spawn() with stdout and stderr redirected to a file (for example a server's log).
		static Result<ProcessID> Spawn(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const ProcessSpawnOptions& options);

		static bool IsProcessAlive(ProcessID processID);
		// Blocks until the process exits or `timeout` passed (an operating-system wait, no polling); true
		// when it has exited. Waits for processes this one started with Spawn(); for any other process it
		// only reports whether it is already gone.
		static bool WaitForExit(ProcessID processID, std::chrono::milliseconds timeout);
		static ProcessID GetCurrentProcessID();

		// Resolves a bare executable name ("dotnet", "git") through PATH. Names that contain a
		// directory are returned unchanged when the file exists.
		static Result<std::filesystem::path> FindExecutable(const std::filesystem::path& name);
	};

	// An exclusive, advisory lock on a file (LockFileEx on Windows, flock elsewhere), for example
	// "only one editor per project". The operating system releases it when the process ends, also
	// after a crash. Move-only; released on destruction.
	class FileLock
	{
	public:
		using NativeHandle = uint64_t;
		static constexpr NativeHandle InvalidHandle = ~0ull;

		FileLock() = default;
		FileLock(FileLock&& other) noexcept;
		FileLock& operator=(FileLock&& other) noexcept;
		FileLock(const FileLock&) = delete;
		FileLock& operator=(const FileLock&) = delete;
		~FileLock();

		// Opens (creating it when missing) and locks `path` without waiting. Fails when another
		// process, or another FileLock of this process, holds the lock.
		static Result<FileLock> TryAcquire(const std::filesystem::path& path);

		bool IsHeld() const { return m_Handle != InvalidHandle; }
		void Release();
	private:
		NativeHandle m_Handle = InvalidHandle;
	};

	// A connected TCP socket on the loopback interface. Move-only; the socket closes on
	// destruction. Every operation takes a timeout; a zero timeout polls without waiting.
	//
	// Full duplex: one thread may send while another receives (a server's writer and reader
	// threads), and Close() may be called from any thread to end both. Other concurrent use of one
	// stream (two senders, two receivers) is not allowed.
	//
	// Line helpers implement the newline-delimited message framing used by the editor's remote
	// protocol: SendLine() appends '\n', ReceiveLine() returns the next line without it.
	class TcpStream
	{
	public:
		using NativeHandle = uint64_t;
		static constexpr NativeHandle InvalidHandle = ~0ull;
		static constexpr size_t DefaultMaxLineLength = 64 * 1024 * 1024;

		TcpStream() = default;
		explicit TcpStream(NativeHandle socket);
		TcpStream(TcpStream&& other) noexcept;
		TcpStream& operator=(TcpStream&& other) noexcept;
		TcpStream(const TcpStream&) = delete;
		TcpStream& operator=(const TcpStream&) = delete;
		~TcpStream();

		// Connects to 127.0.0.1:port.
		static Result<TcpStream> Connect(uint16_t port, std::chrono::milliseconds timeout);

		bool IsOpen() const { return m_Socket.load() != InvalidHandle && !m_Shutdown.load(); }
		// Ends the connection in both directions and wakes a thread blocked in Send/Receive, but
		// keeps the socket allocated: with one thread sending and another receiving, only Close()
		// (after both stopped) releases it, so the number cannot be reused for a new connection
		// while a thread still uses it.
		void Shutdown();
		// Releases the socket. Not safe while another thread uses the stream: Shutdown() first.
		void Close();

		// Sends all of `data`. Failure or a timeout shuts the stream down, since an unknown part of
		// the data may have been sent.
		Result<void> Send(std::string_view data, std::chrono::milliseconds timeout);
		// Receives the bytes that are available, waiting up to `timeout` for the first one. Returns
		// std::nullopt on timeout and an error once the peer closed the connection (the stream is
		// then shut down).
		Result<std::optional<std::string>> Receive(std::chrono::milliseconds timeout);

		// Sends `line` followed by '\n'. `line` must not contain '\n'.
		Result<void> SendLine(std::string_view line, std::chrono::milliseconds timeout);
		// Receives the next '\n'-terminated line (without the terminator, and without a preceding
		// '\r'). Returns std::nullopt when no complete line arrived within `timeout`; data received
		// so far is kept for the next call. A line longer than the maximum length is an error and
		// closes the stream.
		Result<std::optional<std::string>> ReceiveLine(std::chrono::milliseconds timeout);
		void SetMaxLineLength(size_t maxLength) { m_MaxLineLength = maxLength; }
	private:
		Result<std::optional<std::string>> ReceiveAvailable(std::chrono::milliseconds timeout);
		std::optional<std::string> ExtractLine();
	private:
		// Atomic so one thread can shut the stream down while another sends or receives.
		std::atomic<NativeHandle> m_Socket = InvalidHandle;
		std::atomic<bool> m_Shutdown = false;
		std::string m_ReceiveBuffer;
		size_t m_ScannedLength = 0; // prefix of m_ReceiveBuffer known to contain no '\n'
		size_t m_MaxLineLength = DefaultMaxLineLength;
	};

	// A listening TCP socket bound to 127.0.0.1 only, so it is never reachable from other machines.
	class TcpListener
	{
	public:
		TcpListener() = default;
		TcpListener(TcpListener&& other) noexcept;
		TcpListener& operator=(TcpListener&& other) noexcept;
		TcpListener(const TcpListener&) = delete;
		TcpListener& operator=(const TcpListener&) = delete;
		~TcpListener();

		// Listens on 127.0.0.1:port. Port 0 picks a free ephemeral port; see GetPort().
		static Result<TcpListener> Listen(uint16_t port = 0);

		// Accepts the next connection. Returns std::nullopt when none arrived within `timeout`.
		Result<std::optional<TcpStream>> Accept(std::chrono::milliseconds timeout);

		bool IsOpen() const { return m_Socket != TcpStream::InvalidHandle; }
		uint16_t GetPort() const { return m_Port; }
		void Close();
	private:
		TcpStream::NativeHandle m_Socket = TcpStream::InvalidHandle;
		uint16_t m_Port = 0;
	};

}
