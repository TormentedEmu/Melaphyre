#include "mppch.h"
#include "Melaphyre/Core/Platform.h"

#include "Melaphyre/Core/FileSystem.h"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <unordered_map>

extern char** environ;

namespace Melaphyre {

	namespace {

		class ScopedFd
		{
		public:
			ScopedFd() = default;
			explicit ScopedFd(int fd)
				: m_Fd(fd)
			{
			}

			~ScopedFd() { Reset(); }

			ScopedFd(const ScopedFd&) = delete;
			ScopedFd& operator=(const ScopedFd&) = delete;
			ScopedFd(ScopedFd&& other) noexcept
				: m_Fd(std::exchange(other.m_Fd, -1))
			{
			}

			ScopedFd& operator=(ScopedFd&& other) noexcept
			{
				if (this != &other)
					Reset(std::exchange(other.m_Fd, -1));
				return *this;
			}

			int Get() const { return m_Fd; }
			bool IsValid() const { return m_Fd >= 0; }

			void Reset(int fd = -1)
			{
				if (m_Fd >= 0)
					close(m_Fd);
				m_Fd = fd;
			}
		private:
			int m_Fd = -1;
		};

		struct Pipe
		{
			ScopedFd Read;
			ScopedFd Write;
		};

		Result<Pipe> CreatePipe()
		{
			// Neither end may leak into other children; posix_spawn's dup2 clears the flag on the
			// child's own copies. Linux creates the pipe close-on-exec atomically; macOS spawns with
			// POSIX_SPAWN_CLOEXEC_DEFAULT, which closes every descriptor that is not mapped.
			int fds[2] = { -1, -1 };
#if defined(__linux__)
			if (pipe2(fds, O_CLOEXEC) != 0)
				return Error("Cannot create a pipe: {}", std::strerror(errno));
#else
			if (pipe(fds) != 0)
				return Error("Cannot create a pipe: {}", std::strerror(errno));
			fcntl(fds[0], F_SETFD, FD_CLOEXEC);
			fcntl(fds[1], F_SETFD, FD_CLOEXEC);
#endif
			Pipe result;
			result.Read.Reset(fds[0]);
			result.Write.Reset(fds[1]);
			return result;
		}

		class SpawnAttributes
		{
		public:
			SpawnAttributes() { m_Valid = posix_spawnattr_init(&m_Attributes) == 0; }
			~SpawnAttributes()
			{
				if (m_Valid)
					posix_spawnattr_destroy(&m_Attributes);
			}

			SpawnAttributes(const SpawnAttributes&) = delete;
			SpawnAttributes& operator=(const SpawnAttributes&) = delete;

			bool IsValid() const { return m_Valid; }
			posix_spawnattr_t* Get() { return &m_Attributes; }
		private:
			posix_spawnattr_t m_Attributes;
			bool m_Valid = false;
		};

		class SpawnFileActions
		{
		public:
			SpawnFileActions() { m_Valid = posix_spawn_file_actions_init(&m_Actions) == 0; }
			~SpawnFileActions()
			{
				if (m_Valid)
					posix_spawn_file_actions_destroy(&m_Actions);
			}

			SpawnFileActions(const SpawnFileActions&) = delete;
			SpawnFileActions& operator=(const SpawnFileActions&) = delete;

			bool IsValid() const { return m_Valid; }
			posix_spawn_file_actions_t* Get() { return &m_Actions; }
		private:
			posix_spawn_file_actions_t m_Actions;
			bool m_Valid = false;
		};

		// Starts the process in its own process group (so the whole group can be terminated) with
		// stdin from `stdinFd` (-1: /dev/null) and stdout/stderr redirected to the given descriptors.
		Result<pid_t> SpawnProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory, int stdinFd, int stdoutFd, int stderrFd)
		{
			SpawnFileActions actions;
			SpawnAttributes attributes;
			if (!actions.IsValid() || !attributes.IsValid())
				return Error("Cannot start '{}': out of memory", executable);

			if (stdinFd >= 0)
				posix_spawn_file_actions_adddup2(actions.Get(), stdinFd, STDIN_FILENO);
			else
				posix_spawn_file_actions_addopen(actions.Get(), STDIN_FILENO, "/dev/null", O_RDONLY, 0);
			posix_spawn_file_actions_adddup2(actions.Get(), stdoutFd, STDOUT_FILENO);
			posix_spawn_file_actions_adddup2(actions.Get(), stderrFd, STDERR_FILENO);

			posix_spawnattr_setpgroup(attributes.Get(), 0);
#if defined(POSIX_SPAWN_CLOEXEC_DEFAULT)
			const short flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_CLOEXEC_DEFAULT;
#else
			const short flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF;
#endif
			sigset_t defaultSignals;
			sigemptyset(&defaultSignals);
			sigaddset(&defaultSignals, SIGPIPE);
			posix_spawnattr_setsigdefault(attributes.Get(), &defaultSignals);
			posix_spawnattr_setflags(attributes.Get(), flags);

			const std::string path = FileSystem::ToUTF8(executable);
			std::vector<std::string> storage;
			storage.reserve(arguments.size() + 1);
			storage.push_back(path);
			storage.insert(storage.end(), arguments.begin(), arguments.end());
			std::vector<char*> argv;
			argv.reserve(storage.size() + 1);
			for (std::string& argument : storage)
				argv.push_back(argument.data());
			argv.push_back(nullptr);

			// The child's working directory is set with posix_spawn_file_actions_addchdir_np (glibc 2.29+,
			// macOS 10.15+; standardized without the suffix in POSIX 2024), never by changing ours.
			// The executable path is already resolved, so the directory change cannot affect lookup.
#if (defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 29))) || defined(MP_PLATFORM_MACOS)
			const std::string directory = FileSystem::ToUTF8(workingDirectory);
			if (!workingDirectory.empty())
				posix_spawn_file_actions_addchdir_np(actions.Get(), directory.c_str());
#else
			if (!workingDirectory.empty())
				return Error("Cannot start '{}' in '{}': this C library cannot set a child's working directory", executable, workingDirectory);
#endif

			pid_t pid = 0;
			const int error = posix_spawn(&pid, path.c_str(), actions.Get(), attributes.Get(), argv.data(), environ);
			if (error != 0)
				return Error("Cannot start '{}': {}", executable, std::strerror(error));
			return pid;
		}

		// The spawned process changes directory before exec, so a relative executable path is made
		// absolute first: the file that was checked is the file that runs.
		Result<std::filesystem::path> ResolveExecutable(const std::filesystem::path& executable, const std::vector<std::string>& arguments)
		{
			for (const std::string& argument : arguments)
			{
				if (argument.find('\0') != std::string::npos)
					return Error("Cannot start '{}': an argument contains a null character", executable);
			}
			Result<std::filesystem::path> resolved = Process::FindExecutable(executable);
			if (resolved.IsError())
				return resolved;
			std::error_code error;
			std::filesystem::path absolute = std::filesystem::absolute(*resolved, error);
			if (error)
				return Error("Cannot resolve '{}': {}", *resolved, error.message());
			return absolute;
		}

		// Writes all of `data` to a pipe; stops quietly when the reader has gone. SIGPIPE is blocked on
		// this thread so a child that exits without reading does not terminate us; the signal raised
		// by the failed write is thread-directed and discarded when the thread ends.
		void WriteAllToPipe(int fd, std::string_view data)
		{
			sigset_t pipeSignal;
			sigemptyset(&pipeSignal);
			sigaddset(&pipeSignal, SIGPIPE);
			pthread_sigmask(SIG_BLOCK, &pipeSignal, nullptr);
#if defined(F_SETNOSIGPIPE)
			// macOS delivers a pipe write's SIGPIPE to the whole process, not to this thread.
			fcntl(fd, F_SETNOSIGPIPE, 1);
#endif
			while (!data.empty())
			{
				const ssize_t written = write(fd, data.data(), data.size());
				if (written > 0)
				{
					data.remove_prefix(static_cast<size_t>(written));
					continue;
				}
				if (written < 0 && errno == EINTR)
					continue;
				return;
			}
		}

		int DecodeExitStatus(int status)
		{
			if (WIFEXITED(status))
				return WEXITSTATUS(status);
			if (WIFSIGNALED(status))
				return 128 + WTERMSIG(status);
			return -1;
		}

	}

	Result<ProcessResult> Process::Run(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const ProcessRunOptions& options)
	{
		const std::optional<std::chrono::milliseconds>& timeout = options.Timeout;
		Result<std::filesystem::path> resolved = ResolveExecutable(executable, arguments);
		if (resolved.IsError())
			return Error(resolved.GetError());

		Result<Pipe> stdoutPipe = CreatePipe();
		if (stdoutPipe.IsError())
			return Error(stdoutPipe.GetError());
		Result<Pipe> stderrPipe = CreatePipe();
		if (stderrPipe.IsError())
			return Error(stderrPipe.GetError());
		Result<Pipe> stdinPipe = CreatePipe();
		if (stdinPipe.IsError())
			return Error(stdinPipe.GetError());

		Result<pid_t> spawned = SpawnProcess(*resolved, arguments, options.WorkingDirectory, stdinPipe->Read.Get(), stdoutPipe->Write.Get(), stderrPipe->Write.Get());
		if (spawned.IsError())
			return Error(spawned.GetError());
		const pid_t pid = *spawned;

		stdoutPipe->Write.Reset();
		stderrPipe->Write.Reset();
		stdinPipe->Read.Reset();

		// The input is written on its own thread (the child may read it while we read its output);
		// closing the write end ends the child's input.
		std::thread stdinWriter;
		try
		{
			stdinWriter = std::thread([&stdinPipe, &options] {
				WriteAllToPipe(stdinPipe->Write.Get(), options.StandardInput);
				stdinPipe->Write.Reset();
			});
		}
		catch (const std::system_error& error)
		{
			kill(-pid, SIGKILL);
			while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
			{
			}
			return Error("Cannot run '{}': no thread to write its input ({})", *resolved, error.what());
		}
		struct WriterJoin
		{
			std::thread& Thread;
			~WriterJoin() { Thread.join(); }
		} writerJoin{ stdinWriter };
		fcntl(stdoutPipe->Read.Get(), F_SETFL, O_NONBLOCK);
		fcntl(stderrPipe->Read.Get(), F_SETFL, O_NONBLOCK);

		ProcessResult result;
		const auto deadline = timeout ? std::optional(std::chrono::steady_clock::now() + Platform::ClampTimeout(*timeout)) : std::nullopt;
		// After the child exits, descendants that left its process group may still hold the pipes;
		// their output is collected for a short grace period, then the pipes are abandoned.
		std::optional<std::chrono::steady_clock::time_point> drainDeadline;
		constexpr std::chrono::seconds DrainGracePeriod(2);
		bool exited = false;
		int status = 0;
		bool stdoutOpen = true;
		bool stderrOpen = true;

		const size_t limit = options.MaxOutputBytes;
		auto drain = [limit](int fd, std::string& output, bool& open) {
			char buffer[4096];
			for (;;)
			{
				const ssize_t count = read(fd, buffer, sizeof(buffer));
				if (count > 0)
				{
					// At most `limit` bytes are kept (0: all); the rest is read and discarded.
					const size_t received = static_cast<size_t>(count);
					output.append(buffer, limit == 0 ? received : std::min(received, limit - std::min(limit, output.size())));
					continue;
				}
				if (count == 0)
					open = false;
				else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
					open = false;
				return;
			}
		};

		while (!exited || stdoutOpen || stderrOpen)
		{
			if (!exited)
			{
				pid_t waited = 0;
				do
				{
					waited = waitpid(pid, &status, WNOHANG);
				} while (waited < 0 && errno == EINTR);
				// ECHILD: the child was reaped elsewhere (SIGCHLD ignored); its status is unknown.
				if (waited == pid || (waited < 0 && errno == ECHILD))
				{
					if (waited < 0)
						status = -1;
					exited = true;
					// Processes the child started that still hold the pipes open are terminated.
					kill(-pid, SIGKILL);
					drainDeadline = std::chrono::steady_clock::now() + DrainGracePeriod;
				}
			}

			const auto now = std::chrono::steady_clock::now();
			if (!exited && deadline && now >= *deadline)
			{
				result.TimedOut = true;
				kill(-pid, SIGKILL);
				while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
				{
				}
				exited = true;
				drainDeadline = now + DrainGracePeriod;
			}
			if (exited && drainDeadline && now >= *drainDeadline)
				break;

			pollfd descriptors[2] = {};
			nfds_t count = 0;
			if (stdoutOpen)
				descriptors[count++] = { stdoutPipe->Read.Get(), POLLIN, 0 };
			if (stderrOpen)
				descriptors[count++] = { stderrPipe->Read.Get(), POLLIN, 0 };
			if (count > 0)
				poll(descriptors, count, exited ? 100 : 10);
			else if (!exited)
				std::this_thread::sleep_for(std::chrono::milliseconds(5));

			if (stdoutOpen)
				drain(stdoutPipe->Read.Get(), result.StdOut, stdoutOpen);
			if (stderrOpen)
				drain(stderrPipe->Read.Get(), result.StdErr, stderrOpen);
		}

		result.ExitCode = status == -1 ? -1 : DecodeExitStatus(status);
		return result;
	}

	namespace {

		// The processes Spawn() started and whether each has exited (WaitForExit). Never destroyed: the
		// detached reaper threads may still use it while the program exits.
		struct SpawnedProcesses
		{
			std::mutex Mutex;
			std::condition_variable Exited;
			std::unordered_map<pid_t, bool> HasExited;
		};

		SpawnedProcesses& GetSpawnedProcesses()
		{
			static SpawnedProcesses* processes = new SpawnedProcesses();
			return *processes;
		}

	}

	Result<ProcessID> Process::Spawn(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const ProcessSpawnOptions& options)
	{
		Result<std::filesystem::path> resolved = ResolveExecutable(executable, arguments);
		if (resolved.IsError())
			return Error(resolved.GetError());

		const bool toFile = !options.OutputFile.empty();
		const int outputFd = toFile ? open(options.OutputFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644) : open("/dev/null", O_WRONLY | O_CLOEXEC);
		if (outputFd < 0)
		{
			const int error = errno;
			return Error("Cannot open '{}' for the process output: {}", toFile ? options.OutputFile : std::filesystem::path("/dev/null"), std::strerror(error));
		}
		ScopedFd output(outputFd);

		Result<pid_t> spawned = SpawnProcess(*resolved, arguments, options.WorkingDirectory, -1, output.Get(), output.Get());
		if (spawned.IsError())
			return Error(spawned.GetError());

		// Reap the child when it exits so it never lingers as a zombie, and wake WaitForExit.
		const pid_t pid = *spawned;
		{
			SpawnedProcesses& processes = GetSpawnedProcesses();
			std::lock_guard lock(processes.Mutex);
			processes.HasExited[pid] = false;
		}
		std::thread([pid] {
			int status = 0;
			while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
			{
			}
			SpawnedProcesses& processes = GetSpawnedProcesses();
			{
				std::lock_guard lock(processes.Mutex);
				processes.HasExited[pid] = true;
			}
			processes.Exited.notify_all();
		}).detach();
		return static_cast<ProcessID>(pid);
	}

	bool Process::IsProcessAlive(ProcessID processID)
	{
		if (processID == 0)
			return false;
		if (kill(static_cast<pid_t>(processID), 0) == 0)
			return true;
		return errno == EPERM; // exists, but belongs to another user
	}

	bool Process::WaitForExit(ProcessID processID, std::chrono::milliseconds timeout)
	{
		const pid_t pid = static_cast<pid_t>(processID);
		SpawnedProcesses& processes = GetSpawnedProcesses();
		std::unique_lock lock(processes.Mutex);
		if (!processes.HasExited.contains(pid))
			return !IsProcessAlive(processID);
		// Another waiter may have seen it end and forgotten it: gone counts as exited.
		const bool exited = processes.Exited.wait_for(lock, timeout, [&]() {
			const auto it = processes.HasExited.find(pid);
			return it == processes.HasExited.end() || it->second;
		});
		// Its ID may be reused once it is gone.
		if (exited)
			processes.HasExited.erase(pid);
		return exited;
	}

	ProcessID Process::GetCurrentProcessID()
	{
		return static_cast<ProcessID>(getpid());
	}

	Result<std::filesystem::path> Process::FindExecutable(const std::filesystem::path& name)
	{
		if (name.empty())
			return Error("No executable name was given");

		auto isExecutable = [](const std::filesystem::path& candidate) {
			struct stat info = {};
			return stat(candidate.c_str(), &info) == 0 && S_ISREG(info.st_mode) && access(candidate.c_str(), X_OK) == 0;
		};

		if (name.has_parent_path() || name.is_absolute())
		{
			if (isExecutable(name))
				return name;
			return Error("Executable '{}' does not exist or is not executable", name);
		}

		const std::optional<std::string> path = Platform::GetEnv("PATH");
		std::string_view directories = path ? std::string_view(*path) : std::string_view("/usr/local/bin:/usr/bin:/bin");
		while (!directories.empty())
		{
			const size_t separator = directories.find(':');
			const std::string_view directory = directories.substr(0, separator);
			directories = separator == std::string_view::npos ? std::string_view() : directories.substr(separator + 1);
			if (directory.empty())
				continue;

			std::filesystem::path candidate = std::filesystem::path(std::string(directory)) / name;
			if (isExecutable(candidate))
				return candidate;
		}
		return Error("Executable '{}' was not found on PATH", name);
	}

}
