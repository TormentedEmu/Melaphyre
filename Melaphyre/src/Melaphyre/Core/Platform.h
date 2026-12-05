#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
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

	}

	struct ProcessResult
	{
		int ExitCode = -1;    // 128 + signal number when a POSIX process was killed by a signal
		std::string StdOut;   // everything the process wrote to stdout
		std::string StdErr;   // everything the process wrote to stderr
		bool TimedOut = false; // the process was terminated because it exceeded the timeout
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

		// Starts `executable` detached from this process (own session or process group, stdio
		// redirected to the null device) and returns its process ID without waiting.
		static Result<ProcessID> Spawn(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory = {});

		static bool IsProcessAlive(ProcessID processID);
		static ProcessID GetCurrentProcessID();

		// Resolves a bare executable name ("dotnet", "git") through PATH. Names that contain a
		// directory are returned unchanged when the file exists.
		static Result<std::filesystem::path> FindExecutable(const std::filesystem::path& name);
	};

	// A connected TCP socket on the loopback interface. Move-only; the socket closes on
	// destruction. Every operation takes a timeout; a zero timeout polls without waiting.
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

		bool IsOpen() const { return m_Socket != InvalidHandle; }
		void Close();

		// Sends all of `data`. Failure or a timeout closes the stream, since an unknown part of the
		// data may have been sent.
		Result<void> Send(std::string_view data, std::chrono::milliseconds timeout);
		// Receives the bytes that are available, waiting up to `timeout` for the first one. Returns
		// std::nullopt on timeout and an error once the peer closed the connection (the stream is
		// then closed).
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
		NativeHandle m_Socket = InvalidHandle;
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
