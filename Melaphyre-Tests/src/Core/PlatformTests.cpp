#include <doctest/doctest.h>

#include "TestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"

#include <thread>

using namespace Melaphyre;
using namespace std::chrono_literals;

TEST_SUITE("Platform")
{
	TEST_CASE("Platform: the monotonic clock advances")
	{
		const uint64_t first = Platform::GetTimeNanoseconds();
		const uint64_t second = Platform::GetTimeNanoseconds();
		CHECK(second >= first);
		CHECK(Platform::GetTime() > 0.0);
	}

	TEST_CASE("Platform: environment variables")
	{
		const std::string name = "MELAPHYRE_TEST_VARIABLE";
		REQUIRE(Platform::SetEnv(name, "caf\xC3\xA9").IsOk());
		CHECK(Platform::GetEnv(name) == "caf\xC3\xA9");
		REQUIRE(Platform::UnsetEnv(name).IsOk());
		CHECK_FALSE(Platform::GetEnv(name).has_value());

		CHECK(Platform::SetEnv("", "x").IsError());
		CHECK(Platform::SetEnv("A=B", "x").IsError());
		CHECK_FALSE(Platform::GetEnv("A=B").has_value());
	}

	TEST_CASE("Platform: OpenURL rejects schemes other than http, https and mailto")
	{
		CHECK(Platform::OpenURL("file:///etc/passwd").IsError());
		CHECK(Platform::OpenURL("javascript:alert(1)").IsError());
		CHECK(Platform::OpenURL("").IsError());
	}

	TEST_CASE("Process: Run captures stdout, stderr and the exit code")
	{
		const std::filesystem::path self = Tests::GetExecutablePath();
		Result<ProcessResult> result = Process::Run(self, { std::string(Tests::ChildProcessFlag), "7", "out text", "err \"quoted\" text \\" });
		REQUIRE_MESSAGE(result.IsOk(), (result.IsOk() ? "" : result.GetError()));
		CHECK(result->ExitCode == 7);
		CHECK(result->StdOut == "out text");
		CHECK(result->StdErr == "err \"quoted\" text \\");
		CHECK_FALSE(result->TimedOut);
	}

	TEST_CASE("Process: arguments with spaces and empty arguments arrive verbatim")
	{
		const std::filesystem::path self = Tests::GetExecutablePath();
		Result<ProcessResult> result = Process::Run(self, { std::string(Tests::ChildProcessFlag), "0", "", "a  b\tc" });
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 0);
		CHECK(result->StdOut.empty());
		CHECK(result->StdErr == "a  b\tc");
	}

	TEST_CASE("Process: large output on both pipes does not deadlock")
	{
		const std::filesystem::path self = Tests::GetExecutablePath();
		Result<ProcessResult> result = Process::Run(self, { std::string(Tests::ChildProcessFlag), "big", "300000" }, {}, std::chrono::seconds(60));
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 0);
		CHECK(result->StdOut.size() == 300000);
		CHECK(result->StdErr.size() == 300000);
	}

	TEST_CASE("Process: output beyond MaxOutputBytes is read and dropped, memory beyond MaxMemoryBytes fails")
	{
		const std::filesystem::path self = Tests::GetExecutablePath();
		ProcessRunOptions options;
		options.Timeout = std::chrono::seconds(60);
		options.MaxOutputBytes = 1000;
		Result<ProcessResult> result = Process::Run(self, { std::string(Tests::ChildProcessFlag), "big", "300000" }, options);
		REQUIRE(result.IsOk());
		CHECK(result->ExitCode == 0); // the child was never blocked by a full pipe
		CHECK(result->StdOut == std::string(1000, 'o'));
		CHECK(result->StdErr == std::string(1000, 'e'));

		options.MaxOutputBytes = 0;
		options.MaxMemoryBytes = 256ull * 1024 * 1024;
		Result<ProcessResult> small = Process::Run(self, { std::string(Tests::ChildProcessFlag), "alloc", "16" }, options);
		REQUIRE(small.IsOk());
		CHECK(small->ExitCode == 0);
#if defined(MP_PLATFORM_WINDOWS)
		Result<ProcessResult> large = Process::Run(self, { std::string(Tests::ChildProcessFlag), "alloc", "1024" }, options);
		REQUIRE(large.IsOk());
		CHECK(large->ExitCode != 0);
#endif
	}

	TEST_CASE("Process: a timeout terminates the process")
	{
		const std::filesystem::path self = Tests::GetExecutablePath();
		const auto start = std::chrono::steady_clock::now();
		Result<ProcessResult> result = Process::Run(self, { std::string(Tests::ChildProcessFlag), "sleep", "30000" }, {}, std::chrono::milliseconds(300));
		REQUIRE(result.IsOk());
		CHECK(result->TimedOut);
		CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(20));
	}

	TEST_CASE("Process: the working directory applies to the child only")
	{
		Tests::TemporaryDirectory directory;
		const std::filesystem::path before = std::filesystem::current_path();
		Result<ProcessResult> result = Process::Run(Tests::GetExecutablePath(), { std::string(Tests::ChildProcessFlag), "cwd" }, directory.GetPath());
		REQUIRE(result.IsOk());
		CHECK(std::filesystem::equivalent(std::filesystem::path(result->StdOut), directory.GetPath()));
		CHECK(std::filesystem::current_path() == before);
	}

	TEST_CASE("Process: arguments with null characters are rejected")
	{
		std::string argument = "a";
		argument.push_back('\0');
		CHECK(Process::Run(Tests::GetExecutablePath(), { argument }).IsError());
	}

#if defined(MP_PLATFORM_WINDOWS)
	TEST_CASE("Process: batch files are refused (cmd.exe would re-parse the arguments)")
	{
		Tests::TemporaryDirectory directory;
		const std::filesystem::path script = directory / "tool.cmd";
		REQUIRE(FileSystem::WriteText(script, "@echo off\r\necho %1\r\n").IsOk());
		Result<ProcessResult> result = Process::Run(script, { "hello & whoami" });
		REQUIRE(result.IsError());
		CHECK(result.GetError().find("batch") != std::string::npos);
	}
#endif

	TEST_CASE("Process: starting a missing executable is an error")
	{
		CHECK(Process::Run("melaphyre-this-program-does-not-exist", {}).IsError());
		CHECK(Process::FindExecutable("melaphyre-this-program-does-not-exist").IsError());
		CHECK(Process::Run(std::filesystem::path("Z:/no/such/dir/tool"), {}).IsError());
	}

	TEST_CASE("Process: WaitForExit blocks until a spawned process ends")
	{
		const std::filesystem::path self = Tests::GetExecutablePath();
		Result<ProcessID> quick = Process::Spawn(self, { std::string(Tests::ChildProcessFlag), "sleep", "0" });
		REQUIRE(quick.IsOk());
		CHECK(Process::WaitForExit(*quick, 60s));
		// A child that sleeps two seconds is still running a millisecond from now; the long wait sees it end.
		Result<ProcessID> slow = Process::Spawn(self, { std::string(Tests::ChildProcessFlag), "sleep", "2000" });
		REQUIRE(slow.IsOk());
		CHECK_FALSE(Process::WaitForExit(*slow, 1ms));
		CHECK(Process::WaitForExit(*slow, 60s));
		CHECK(Process::WaitForExit(0, 1ms));
	}

	TEST_CASE("Process: current process is alive, process 0 is not")
	{
		CHECK(Process::IsProcessAlive(Process::GetCurrentProcessID()));
		CHECK_FALSE(Process::IsProcessAlive(0));
	}

	TEST_CASE("Tcp: loopback round trip with line framing")
	{
		Result<TcpListener> listener = TcpListener::Listen(0);
		REQUIRE_MESSAGE(listener.IsOk(), (listener.IsOk() ? "" : listener.GetError()));
		REQUIRE(listener->GetPort() != 0);

		Result<TcpStream> client = TcpStream::Connect(listener->GetPort(), 2000ms);
		REQUIRE_MESSAGE(client.IsOk(), (client.IsOk() ? "" : client.GetError()));

		Result<std::optional<TcpStream>> accepted = listener->Accept(2000ms);
		REQUIRE(accepted.IsOk());
		REQUIRE(accepted->has_value());
		TcpStream server = std::move(**accepted);

		REQUIRE(client->SendLine("{\"method\":\"ping\"}", 1000ms).IsOk());
		REQUIRE(client->Send("second\r\nthird", 1000ms).IsOk());

		Result<std::optional<std::string>> line = server.ReceiveLine(2000ms);
		REQUIRE(line.IsOk());
		REQUIRE(line->has_value());
		CHECK(**line == "{\"method\":\"ping\"}");

		line = server.ReceiveLine(2000ms);
		REQUIRE(line.IsOk());
		REQUIRE(line->has_value());
		CHECK(**line == "second");

		// "third" has no terminator yet: no line within the timeout, and nothing is lost.
		line = server.ReceiveLine(50ms);
		REQUIRE(line.IsOk());
		CHECK_FALSE(line->has_value());
		REQUIRE(client->SendLine("", 1000ms).IsOk());
		line = server.ReceiveLine(2000ms);
		REQUIRE(line.IsOk());
		REQUIRE(line->has_value());
		CHECK(**line == "third");

		CHECK(client->SendLine("a\nb", 1000ms).IsError());

		// Closing one side surfaces as an error on the other.
		client->Close();
		Result<std::optional<std::string>> afterClose = server.ReceiveLine(2000ms);
		CHECK(afterClose.IsError());
		CHECK_FALSE(server.IsOpen());
	}

	TEST_CASE("Tcp: accept and receive time out without data")
	{
		Result<TcpListener> listener = TcpListener::Listen(0);
		REQUIRE(listener.IsOk());
		Result<std::optional<TcpStream>> accepted = listener->Accept(10ms);
		REQUIRE(accepted.IsOk());
		CHECK_FALSE(accepted->has_value());
	}

	TEST_CASE("Tcp: lines longer than the limit close the stream")
	{
		Result<TcpListener> listener = TcpListener::Listen(0);
		REQUIRE(listener.IsOk());
		Result<TcpStream> client = TcpStream::Connect(listener->GetPort(), 2000ms);
		REQUIRE(client.IsOk());
		Result<std::optional<TcpStream>> accepted = listener->Accept(2000ms);
		REQUIRE((accepted.IsOk() && accepted->has_value()));
		TcpStream server = std::move(**accepted);
		server.SetMaxLineLength(16);

		REQUIRE(client->Send(std::string(64, 'x'), 1000ms).IsOk());
		Result<std::optional<std::string>> line = server.ReceiveLine(2000ms);
		CHECK(line.IsError());
		CHECK_FALSE(server.IsOpen());
	}

	TEST_CASE("Tcp: connecting to a closed port fails")
	{
		uint16_t port = 0;
		{
			Result<TcpListener> listener = TcpListener::Listen(0);
			REQUIRE(listener.IsOk());
			port = listener->GetPort();
		}
		CHECK(TcpStream::Connect(port, 1000ms).IsError());
	}
}

TEST_SUITE("FileSystem")
{
	TEST_CASE("FileSystem: text and binary round trips")
	{
		Tests::TemporaryDirectory directory;
		const std::filesystem::path textPath = directory / "nested" / "text.txt";
		REQUIRE(FileSystem::CreateDirectories(textPath.parent_path()).IsOk());

		REQUIRE(FileSystem::WriteText(textPath, "line 1\nline 2 \xC3\xA9").IsOk());
		Result<std::string> text = FileSystem::ReadText(textPath);
		REQUIRE(text.IsOk());
		CHECK(*text == "line 1\nline 2 \xC3\xA9");

		const std::vector<uint8_t> bytes = { 0, 1, 2, 255, 0, 42 };
		const std::filesystem::path binaryPath = directory / "data.bin";
		REQUIRE(FileSystem::WriteBinary(binaryPath, bytes).IsOk());
		Result<ScopedBuffer> binary = FileSystem::ReadBinary(binaryPath);
		REQUIRE(binary.IsOk());
		REQUIRE(binary->Size() == bytes.size());
		CHECK(std::memcmp(binary->Data(), bytes.data(), bytes.size()) == 0);

		CHECK(FileSystem::Exists(textPath));
		CHECK(FileSystem::IsDirectory(directory.GetPath()));
		CHECK_FALSE(FileSystem::IsDirectory(textPath));
	}

	TEST_CASE("FileSystem: atomic writes replace the file and leave no temporaries")
	{
		Tests::TemporaryDirectory directory;
		const std::filesystem::path path = directory / "scene.yaml";
		REQUIRE(FileSystem::WriteTextAtomic(path, "first").IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(path, "second").IsOk());
		CHECK(*FileSystem::ReadText(path) == "second");

		size_t fileCount = 0;
		for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(directory.GetPath()))
			fileCount++;
		CHECK(fileCount == 1);
	}

	TEST_CASE("FileSystem: reading a missing file is an error")
	{
		Tests::TemporaryDirectory directory;
		CHECK(FileSystem::ReadText(directory / "missing.txt").IsError());
		CHECK(FileSystem::ReadBinary(directory / "missing.bin").IsError());
		CHECK_FALSE(FileSystem::Exists(directory / "missing.txt"));
	}

	TEST_CASE("FileSystem: well-known directories")
	{
		Result<std::filesystem::path> executable = FileSystem::GetExecutablePath();
		REQUIRE(executable.IsOk());
		CHECK(std::filesystem::exists(*executable));
		CHECK(FileSystem::GetExecutableDirectory().IsOk());

		Result<std::filesystem::path> userData = FileSystem::GetUserDataDirectory();
		REQUIRE(userData.IsOk());
		CHECK(userData->is_absolute());
		CHECK(FileSystem::ToUTF8(userData->filename()) == "Melaphyre");

		Result<std::filesystem::path> logs = FileSystem::GetUserLogDirectory();
		REQUIRE(logs.IsOk());
		CHECK(logs->is_absolute());
	}

	TEST_CASE("FileSystem: the resources directory honours MELAPHYRE_RESOURCES")
	{
		Tests::TemporaryDirectory directory;
		REQUIRE(Platform::SetEnv("MELAPHYRE_RESOURCES", FileSystem::ToUTF8(directory.GetPath())).IsOk());
		Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory();
		REQUIRE(Platform::UnsetEnv("MELAPHYRE_RESOURCES").IsOk());
		REQUIRE(resources.IsOk());
		CHECK(std::filesystem::equivalent(*resources, directory.GetPath()));
	}

	TEST_CASE("FileSystem: UTF-8 path conversion round-trips")
	{
		const std::string name = "Assets/Sc\xC3\xA8nes/Level \xE2\x82\xAC.scene";
		CHECK(FileSystem::ToUTF8(FileSystem::FromUTF8(name)) == name);
	}
}

TEST_SUITE("Log")
{
	TEST_CASE("LogBuffer: sequence numbers and incremental reads")
	{
		LogBuffer buffer(4);
		auto logger = std::make_shared<spdlog::logger>("Test", std::shared_ptr<spdlog::sinks::sink>(&buffer, [](auto*) {}));
		logger->set_level(spdlog::level::trace);

		logger->info("one");
		logger->warn("two");
		CHECK(buffer.GetSize() == 2);
		const uint64_t afterTwo = buffer.GetLatestSequence();

		logger->error("three");
		std::vector<LogEntry> newer = buffer.GetEntriesAfter(afterTwo);
		REQUIRE(newer.size() == 1);
		CHECK(newer[0].Message == "three");
		CHECK(newer[0].Level == LogLevel::Error);
		CHECK(newer[0].Logger == "Test");
		CHECK(newer[0].Sequence == afterTwo + 1);
	}

	TEST_CASE("LogBuffer: the oldest entries are dropped at capacity")
	{
		LogBuffer buffer(3);
		auto logger = std::make_shared<spdlog::logger>("Test", std::shared_ptr<spdlog::sinks::sink>(&buffer, [](auto*) {}));
		for (int i = 0; i < 10; i++)
			logger->info("message {}", i);

		CHECK(buffer.GetSize() == 3);
		std::vector<LogEntry> all = buffer.GetEntriesAfter(0);
		REQUIRE(all.size() == 3);
		CHECK(all[0].Message == "message 7");
		CHECK(all[2].Message == "message 9");
		CHECK(all[1].Sequence == all[0].Sequence + 1);

		std::vector<LogEntry> limited = buffer.GetEntriesAfter(0, 2);
		REQUIRE(limited.size() == 2);
		CHECK(limited[0].Message == "message 7");

		buffer.Clear();
		CHECK(buffer.GetSize() == 0);
		logger->info("after clear");
		CHECK(buffer.GetLatestSequence() > all[2].Sequence);
	}

	TEST_CASE("Log: engine and client loggers write to the shared buffer")
	{
		REQUIRE(Log::IsInitialized());
		const Ref<LogBuffer>& buffer = Log::GetBuffer();
		REQUIRE(buffer);

		const uint64_t before = buffer->GetLatestSequence();
		MP_CORE_INFO("core message {}", 1);
		MP_WARN("client message {}", 2);
		std::vector<LogEntry> entries = buffer->GetEntriesAfter(before);
		REQUIRE(entries.size() == 2);
		CHECK(entries[0].Message == "core message 1");
		CHECK(entries[1].Message == "client message 2");
		CHECK(entries[1].Level == LogLevel::Warning);
		CHECK(entries[0].Logger != entries[1].Logger);
	}
}
