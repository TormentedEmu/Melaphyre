#include "mppch.h"
#include "Melaphyre/Core/Platform.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Platform/Windows/WindowsUtils.h"

#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <thread>

namespace Melaphyre {

	namespace {

		// Quotes one argument so that CommandLineToArgvW() and the Microsoft C runtime parse it back
		// verbatim (backslashes are literal unless they precede a double quote).
		void AppendQuotedArgument(std::wstring& commandLine, const std::wstring& argument)
		{
			if (!commandLine.empty())
				commandLine.push_back(L' ');

			if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
			{
				commandLine.append(argument);
				return;
			}

			commandLine.push_back(L'"');
			for (auto it = argument.begin();; ++it)
			{
				size_t backslashes = 0;
				while (it != argument.end() && *it == L'\\')
				{
					++it;
					++backslashes;
				}

				if (it == argument.end())
				{
					// Double the trailing backslashes so the closing quote is not escaped.
					commandLine.append(backslashes * 2, L'\\');
					break;
				}
				if (*it == L'"')
				{
					commandLine.append(backslashes * 2 + 1, L'\\');
					commandLine.push_back(L'"');
				}
				else
				{
					commandLine.append(backslashes, L'\\');
					commandLine.push_back(*it);
				}
			}
			commandLine.push_back(L'"');
		}

		std::wstring BuildCommandLine(const std::filesystem::path& executable, const std::vector<std::string>& arguments)
		{
			std::wstring commandLine;
			AppendQuotedArgument(commandLine, executable.wstring());
			for (const std::string& argument : arguments)
				AppendQuotedArgument(commandLine, Unicode::ToWide(argument));
			return commandLine;
		}

		// CreateProcessW silently runs .bat and .cmd files through cmd.exe, which re-parses the
		// command line (&, |, %VAR%, ^): arguments would no longer be passed verbatim.
		bool IsBatchFile(const std::filesystem::path& path)
		{
			std::wstring extension = path.extension().wstring();
			while (!extension.empty() && (extension.back() == L'.' || extension.back() == L' '))
				extension.pop_back();
			for (wchar_t& character : extension)
				character = static_cast<wchar_t>(std::towlower(character));
			return extension == L".bat" || extension == L".cmd";
		}

		Result<void> ValidateArguments(const std::vector<std::string>& arguments)
		{
			for (const std::string& argument : arguments)
			{
				if (argument.find('\0') != std::string::npos)
					return Error("an argument contains a null character");
			}
			return {};
		}

		Result<std::filesystem::path> ResolveExecutable(const std::filesystem::path& executable, const std::vector<std::string>& arguments)
		{
			if (executable.empty())
				return Error("No executable was given");
			if (Result<void> valid = ValidateArguments(arguments); valid.IsError())
				return Error("Cannot start '{}': {}", executable, valid.GetError());
			Result<std::filesystem::path> resolved = Process::FindExecutable(executable);
			if (resolved.IsError())
				return resolved;
			if (IsBatchFile(*resolved))
				return Error("Cannot start '{}': batch files run through cmd.exe and cannot receive arguments safely", *resolved);
			std::error_code error;
			std::filesystem::path absolute = std::filesystem::absolute(*resolved, error);
			return error ? *resolved : absolute;
		}

		struct Pipe
		{
			Windows::ScopedHandle Read;
			Windows::ScopedHandle Write;
		};

		// Creates a pipe whose `childEnd` the child inherits; the other end stays private. Both ends
		// start non-inheritable so that no other CreateProcess running meanwhile (a plugin's, say)
		// can inherit the private end and keep the pipe open.
		enum class ChildEnd
		{
			Read,
			Write
		};
		Result<Pipe> CreateChildPipe(ChildEnd childEnd)
		{
			HANDLE readHandle = nullptr;
			HANDLE writeHandle = nullptr;
			if (!CreatePipe(&readHandle, &writeHandle, nullptr, 0))
				return Error("Cannot create a pipe: {}", Windows::FormatLastError());

			Pipe pipe;
			pipe.Read.Reset(readHandle);
			pipe.Write.Reset(writeHandle);
			const HANDLE inherited = childEnd == ChildEnd::Read ? pipe.Read.Get() : pipe.Write.Get();
			if (!SetHandleInformation(inherited, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
				return Error("Cannot configure a pipe: {}", Windows::FormatLastError());
			return pipe;
		}

		// The child writes (its stdout/stderr).
		Result<Pipe> CreateOutputPipe()
		{
			return CreateChildPipe(ChildEnd::Write);
		}
		// The child reads (its stdin).
		Result<Pipe> CreateInputPipe()
		{
			return CreateChildPipe(ChildEnd::Read);
		}

		// Writes all of `data`; stops quietly when the reader has gone (the child exited or closed stdin).
		void WriteAll(HANDLE handle, std::string_view data)
		{
			while (!data.empty())
			{
				const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size(), 1u << 20));
				DWORD written = 0;
				if (!WriteFile(handle, data.data(), chunk, &written, nullptr) || written == 0)
					return;
				data.remove_prefix(written);
			}
		}

		// An inheritable handle to `path` (created or truncated) for a child's output. stdout and
		// stderr share the handle, hence its file position: their writes never overlap.
		Result<Windows::ScopedHandle> OpenOutputFile(const std::filesystem::path& path)
		{
			SECURITY_ATTRIBUTES attributes = {};
			attributes.nLength = sizeof(attributes);
			attributes.bInheritHandle = TRUE;
			HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &attributes, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (handle == INVALID_HANDLE_VALUE)
				return Error("Cannot open '{}' for the process output: {}", path, Windows::FormatLastError());
			return Windows::ScopedHandle(handle);
		}

		Result<Windows::ScopedHandle> OpenNullDevice(DWORD access)
		{
			SECURITY_ATTRIBUTES attributes = {};
			attributes.nLength = sizeof(attributes);
			attributes.bInheritHandle = TRUE;
			HANDLE handle = CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes, OPEN_EXISTING, 0, nullptr);
			if (handle == INVALID_HANDLE_VALUE)
				return Error("Cannot open the null device: {}", Windows::FormatLastError());
			return Windows::ScopedHandle(handle);
		}

		// Reads until the pipe closes; keeps at most `limit` bytes (0: all) and discards the rest.
		void ReadAll(HANDLE handle, std::string& output, size_t limit)
		{
			char buffer[4096];
			DWORD read = 0;
			while (ReadFile(handle, buffer, sizeof(buffer), &read, nullptr) && read > 0)
			{
				const size_t keep = limit == 0 ? read : std::min<size_t>(read, limit - std::min(limit, output.size()));
				output.append(buffer, keep);
			}
		}

		// Starts a process whose standard handles are exactly `handles` (stdin, stdout, stderr), which
		// are the only handles it inherits.
		Result<PROCESS_INFORMATION> StartProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory, HANDLE (&handles)[3], DWORD creationFlags)
		{
			SIZE_T attributeListSize = 0;
			InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeListSize);
			std::vector<std::byte> attributeListStorage(attributeListSize);
			auto* attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeListStorage.data());
			if (!InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeListSize))
				return Error("Cannot start '{}': {}", executable, Windows::FormatLastError());

			// The same handle may appear more than once in the standard handles; the inheritance
			// list must not contain duplicates.
			HANDLE inheritList[3] = {};
			size_t inheritCount = 0;
			for (HANDLE handle : handles)
			{
				if (std::find(inheritList, inheritList + inheritCount, handle) == inheritList + inheritCount)
					inheritList[inheritCount++] = handle;
			}

			const bool attributeSet = UpdateProcThreadAttribute(attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inheritList, inheritCount * sizeof(HANDLE), nullptr, nullptr) != FALSE;
			if (!attributeSet)
			{
				const std::string error = Windows::FormatLastError();
				DeleteProcThreadAttributeList(attributeList);
				return Error("Cannot start '{}': {}", executable, error);
			}

			STARTUPINFOEXW startupInfo = {};
			startupInfo.StartupInfo.cb = sizeof(startupInfo);
			startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
			startupInfo.StartupInfo.hStdInput = handles[0];
			startupInfo.StartupInfo.hStdOutput = handles[1];
			startupInfo.StartupInfo.hStdError = handles[2];
			startupInfo.lpAttributeList = attributeList;

			std::wstring commandLine = BuildCommandLine(executable, arguments);
			const std::wstring directory = workingDirectory.empty() ? std::wstring() : workingDirectory.wstring();

			PROCESS_INFORMATION processInfo = {};
			const BOOL created = CreateProcessW(executable.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
				creationFlags | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, nullptr,
				directory.empty() ? nullptr : directory.c_str(), &startupInfo.StartupInfo, &processInfo);
			const DWORD createError = GetLastError();
			DeleteProcThreadAttributeList(attributeList);

			if (!created)
				return Error("Cannot start '{}': {}", executable, Windows::FormatError(createError));
			return processInfo;
		}

	}

	Result<ProcessResult> Process::Run(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const ProcessRunOptions& options)
	{
		const std::filesystem::path& workingDirectory = options.WorkingDirectory;
		const std::optional<std::chrono::milliseconds>& timeout = options.Timeout;
		Result<std::filesystem::path> resolved = ResolveExecutable(executable, arguments);
		if (resolved.IsError())
			return Error(resolved.GetError());

		Result<Pipe> stdoutPipe = CreateOutputPipe();
		if (stdoutPipe.IsError())
			return Error(stdoutPipe.GetError());
		Result<Pipe> stderrPipe = CreateOutputPipe();
		if (stderrPipe.IsError())
			return Error(stderrPipe.GetError());
		Result<Pipe> stdinPipe = CreateInputPipe();
		if (stdinPipe.IsError())
			return Error(stdinPipe.GetError());

		// The job owns the child and everything it starts: closing it terminates them all.
		Windows::ScopedHandle job(CreateJobObjectW(nullptr, nullptr));
		if (!job.IsValid())
			return Error("Cannot create a job object: {}", Windows::FormatLastError());
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if (options.MaxMemoryBytes != 0)
		{
			limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_JOB_MEMORY;
			limits.JobMemoryLimit = static_cast<SIZE_T>(options.MaxMemoryBytes);
		}
		if (!SetInformationJobObject(job.Get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
			return Error("Cannot configure a job object: {}", Windows::FormatLastError());

		HANDLE handles[3] = { stdinPipe->Read.Get(), stdoutPipe->Write.Get(), stderrPipe->Write.Get() };
		Result<PROCESS_INFORMATION> started = StartProcess(*resolved, arguments, workingDirectory, handles, CREATE_SUSPENDED | CREATE_NO_WINDOW);
		if (started.IsError())
			return Error(started.GetError());

		Windows::ScopedHandle process(started->hProcess);
		Windows::ScopedHandle thread(started->hThread);
		if (!AssignProcessToJobObject(job.Get(), process.Get()))
		{
			const std::string error = Windows::FormatLastError();
			TerminateProcess(process.Get(), 1);
			return Error("Cannot start '{}': {}", *resolved, error);
		}
		ResumeThread(thread.Get());

		// The child holds its own copies of the write ends; closing ours lets the reads end once the
		// child (and everything it started) has exited.
		stdoutPipe->Write.Reset();
		stderrPipe->Write.Reset();
		stdinPipe->Read.Reset();

		// Both pipes are drained on their own threads so neither can fill up and block the child while
		// this thread enforces the timeout; the input is written on a third one, which closes the
		// child's stdin when done.
		ProcessResult result;
		std::thread stderrReader;
		std::thread stdoutReader;
		std::thread stdinWriter;
		try
		{
			stderrReader = std::thread([&] { ReadAll(stderrPipe->Read.Get(), result.StdErr, options.MaxOutputBytes); });
			stdoutReader = std::thread([&] { ReadAll(stdoutPipe->Read.Get(), result.StdOut, options.MaxOutputBytes); });
			stdinWriter = std::thread([&] {
				WriteAll(stdinPipe->Write.Get(), options.StandardInput);
				stdinPipe->Write.Reset();
			});
		}
		catch (const std::system_error& error)
		{
			// Ending the job closes the child's ends of the pipes, so a started reader finishes.
			TerminateJobObject(job.Get(), 1);
			if (stderrReader.joinable())
				stderrReader.join();
			if (stdoutReader.joinable())
				stdoutReader.join();
			return Error("Cannot run '{}': no thread to read its output ({})", *resolved, error.what());
		}

		const DWORD waitTime = timeout ? static_cast<DWORD>(std::clamp<int64_t>(timeout->count(), 0, int64_t(INFINITE) - 1)) : INFINITE;
		if (WaitForSingleObject(process.Get(), waitTime) == WAIT_TIMEOUT)
		{
			result.TimedOut = true;
			TerminateJobObject(job.Get(), 1);
			WaitForSingleObject(process.Get(), INFINITE);
		}

		// Processes the child started cannot leave the job; terminating it ends any that still hold
		// the pipes open.
		TerminateJobObject(job.Get(), 1);
		stdoutReader.join();
		stderrReader.join();
		stdinWriter.join(); // the child's end is closed, so a pending write has failed by now

		DWORD exitCode = 0;
		GetExitCodeProcess(process.Get(), &exitCode);
		result.ExitCode = static_cast<int>(exitCode);
		return result;
	}

	Result<ProcessID> Process::Spawn(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const ProcessSpawnOptions& options)
	{
		const std::filesystem::path& workingDirectory = options.WorkingDirectory;
		Result<std::filesystem::path> resolved = ResolveExecutable(executable, arguments);
		if (resolved.IsError())
			return Error(resolved.GetError());

		Result<Windows::ScopedHandle> nullInput = OpenNullDevice(GENERIC_READ);
		if (nullInput.IsError())
			return Error(nullInput.GetError());
		Result<Windows::ScopedHandle> output = options.OutputFile.empty() ? OpenNullDevice(GENERIC_WRITE) : OpenOutputFile(options.OutputFile);
		if (output.IsError())
			return Error(output.GetError());

		HANDLE handles[3] = { nullInput->Get(), output->Get(), output->Get() };
		Result<PROCESS_INFORMATION> started = StartProcess(*resolved, arguments, workingDirectory, handles, CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB);
		if (started.IsError())
		{
			// The calling process may itself run in a job that forbids breaking away.
			started = StartProcess(*resolved, arguments, workingDirectory, handles, CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW);
			if (started.IsError())
				return Error(started.GetError());
		}

		CloseHandle(started->hThread);
		CloseHandle(started->hProcess);
		return static_cast<ProcessID>(started->dwProcessId);
	}

	bool Process::IsProcessAlive(ProcessID processID)
	{
		if (processID == 0)
			return false;

		Windows::ScopedHandle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processID));
		if (!process.IsValid())
			return GetLastError() == ERROR_ACCESS_DENIED; // exists, but belongs to someone else
		return WaitForSingleObject(process.Get(), 0) == WAIT_TIMEOUT;
	}

	bool Process::WaitForExit(ProcessID processID, std::chrono::milliseconds timeout)
	{
		if (processID == 0)
			return true;
		Windows::ScopedHandle process(OpenProcess(SYNCHRONIZE, FALSE, processID));
		if (!process.IsValid())
			return !IsProcessAlive(processID);
		// INFINITE (0xFFFFFFFF) is reserved: longer waits are capped just below it.
		const int64_t milliseconds = std::clamp<int64_t>(timeout.count(), 0, static_cast<int64_t>(INFINITE) - 1);
		return WaitForSingleObject(process.Get(), static_cast<DWORD>(milliseconds)) == WAIT_OBJECT_0;
	}

	ProcessID Process::GetCurrentProcessID()
	{
		return static_cast<ProcessID>(GetCurrentProcessId());
	}

	Result<std::filesystem::path> Process::FindExecutable(const std::filesystem::path& name)
	{
		if (name.empty())
			return Error("No executable name was given");

		if (name.has_parent_path() || name.is_absolute())
		{
			std::error_code error;
			if (std::filesystem::is_regular_file(name, error))
				return name;
			std::filesystem::path withExtension = name;
			withExtension += L".exe";
			if (!name.has_extension() && std::filesystem::is_regular_file(withExtension, error))
				return withExtension;
			return Error("Executable '{}' does not exist", name);
		}

		// Only the directories on PATH are searched (SearchPathW with a null path would look in the
		// current directory first, letting a project folder shadow tools such as git or dotnet).
		const std::optional<std::string> path = Platform::GetEnv("PATH");
		const std::wstring directories = path ? Unicode::ToWide(*path) : std::wstring();
		size_t start = 0;
		while (start <= directories.size())
		{
			size_t end = directories.find(L';', start);
			if (end == std::wstring::npos)
				end = directories.size();
			std::wstring directory = directories.substr(start, end - start);
			start = end + 1;
			if (directory.size() >= 2 && directory.front() == L'"' && directory.back() == L'"')
				directory = directory.substr(1, directory.size() - 2);
			if (directory.empty())
				continue;

			std::error_code error;
			std::filesystem::path candidate = std::filesystem::path(directory) / name;
			if (name.has_extension() && std::filesystem::is_regular_file(candidate, error))
				return candidate;
			candidate += L".exe";
			if (std::filesystem::is_regular_file(candidate, error))
				return candidate;
		}
		return Error("Executable '{}' was not found on PATH", name);
	}

}
