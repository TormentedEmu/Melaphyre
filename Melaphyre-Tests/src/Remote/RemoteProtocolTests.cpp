#include <doctest/doctest.h>

#include "TestUtils.h"

#include "Remote/BatchFile.h"
#include "Remote/CliMessages.h"
#include "Remote/CliParams.h"
#include "Remote/JsonRpc.h"
#include "Remote/LineFramer.h"
#include "Remote/SessionFile.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <thread>

// The pure parts of the remote protocol: line framing, JSON-RPC parsing, the session file, CLI
// parameters and messages, and batch files; and the platform services they rely on.

using namespace Melaphyre;

namespace {

	std::vector<std::string> Frame(LineFramer& framer, std::string_view bytes, int* overflows = nullptr)
	{
		std::vector<std::string> lines;
		framer.Append(bytes, [&](std::string_view line) { lines.emplace_back(line); }, [&] {
			if (overflows)
				(*overflows)++;
		});
		return lines;
	}

	Json ErrorOf(const RpcItem& item)
	{
		return item.ErrorResponse.value("error", Json::object());
	}

}

TEST_SUITE("Remote")
{
	TEST_CASE("Remote: the line framer splits, strips CR, skips empty lines and resynchronizes after overflow")
	{
		LineFramer framer(10);
		CHECK(Frame(framer, "ab").empty());
		CHECK(Frame(framer, "c\r\n\nde\n") == std::vector<std::string>{ "abc", "de" });
		CHECK(framer.GetBufferedBytes() == 0);
		CHECK(Frame(framer, "0123456789\n") == std::vector<std::string>{ "0123456789" }); // exactly the limit

		int overflows = 0;
		CHECK(Frame(framer, "0123456789A", &overflows).empty());
		CHECK(Frame(framer, "BCDEF", &overflows).empty()); // still inside the long line
		CHECK(Frame(framer, "GH\nok\n", &overflows) == std::vector<std::string>{ "ok" });
		CHECK(overflows == 1);

		// One byte at a time.
		std::vector<std::string> lines;
		for (char character : std::string("x\ny\n"))
		{
			for (std::string& line : Frame(framer, std::string_view(&character, 1)))
				lines.push_back(std::move(line));
		}
		CHECK(lines == std::vector<std::string>{ "x", "y" });
		Frame(framer, "tail");
		CHECK(framer.TakeRemainder() == "tail");
		CHECK_FALSE(framer.TakeRemainder().has_value());
	}

	TEST_CASE("Remote: JSON-RPC parsing accepts requests and answers malformed messages")
	{
		RpcMessage message = JsonRpc::Parse(R"({"jsonrpc":"2.0","id":7,"method":"entity.create","params":{"name":"A"}})");
		REQUIRE(message.Items.size() == 1);
		REQUIRE(message.Items[0].Request);
		CHECK(message.Items[0].Request->Id == 7);
		CHECK(message.Items[0].Request->HasId);
		CHECK(message.Items[0].Request->Params["name"] == "A");

		message = JsonRpc::Parse(R"({"jsonrpc":"2.0","method":"log.clear"})");
		CHECK_FALSE(message.Items[0].Request->HasId);

		message = JsonRpc::Parse("{\"jsonrpc\":\"2.0\",");
		CHECK(ErrorOf(message.Items[0])["code"] == -32700);
		CHECK(ErrorOf(message.Items[0])["data"]["byte"].get<int>() > 0);
		CHECK(message.Items[0].ErrorResponse["id"].is_null());

		CHECK(ErrorOf(JsonRpc::Parse(R"({"id":1,"method":"x"})").Items[0])["code"] == -32600);
		CHECK(JsonRpc::Parse(R"({"id":1,"method":"x"})").Items[0].ErrorResponse["id"] == 1);
		CHECK(ErrorOf(JsonRpc::Parse(R"({"jsonrpc":"2.0","id":null,"method":"x"})").Items[0])["code"] == -32600);
		CHECK(ErrorOf(JsonRpc::Parse(R"({"jsonrpc":"2.0","id":1.5,"method":"x"})").Items[0])["code"] == -32600);
		CHECK(ErrorOf(JsonRpc::Parse(R"({"jsonrpc":"2.0","id":1,"method":"x","params":[1]})").Items[0])["code"] == -32602);
		CHECK(ErrorOf(JsonRpc::Parse(R"({"jsonrpc":"2.0","id":1,"method":""})").Items[0])["code"] == -32600);
		CHECK(ErrorOf(JsonRpc::Parse("[]").Items[0])["code"] == -32600);
		CHECK(ErrorOf(JsonRpc::Parse(std::string(100, '[') + std::string(100, ']')).Items[0])["code"] == -32600);

		message = JsonRpc::Parse(R"([{"jsonrpc":"2.0","id":"a","method":"x"},{"jsonrpc":"2.0","method":"y"},42])");
		CHECK(message.IsBatch);
		REQUIRE(message.Items.size() == 3);
		CHECK(message.Items[0].Request->Id == "a");
		CHECK(ErrorOf(message.Items[2])["code"] == -32600);

		const Json error = JsonRpc::MakeError(3, CommandError::Make(ErrorCode::EntityNotFound, "Entity 'X' not found", "Use entity.find."));
		CHECK(error["error"]["code"] == 1101);
		CHECK(error["error"]["data"]["name"] == "EntityNotFound");
		CHECK(error["error"]["data"]["hint"] == "Use entity.find.");
		const CommandError roundTrip = CommandError::FromJson(error["error"]);
		CHECK(roundTrip.Code == ErrorCode::EntityNotFound);
		CHECK(roundTrip.Describe() == "EntityNotFound (1101): Entity 'X' not found\nHint: Use entity.find.");
	}

	TEST_CASE("Remote: the session file round-trips, is private and holds a fresh token")
	{
		Tests::TemporaryDirectory directory("MelaphyreSession");
		EditorSession session;
		session.Pid = 1234;
		session.Port = 50000;
		Result<std::string> token = SessionFile::GenerateToken();
		REQUIRE(token.IsOk());
		CHECK(token->size() == 64);
		CHECK(*token != *SessionFile::GenerateToken());
		session.Token = *token;
		session.Mode = "headless";
		const std::filesystem::path file = SessionFile::GetPath(directory.GetPath());
		REQUIRE(SessionFile::Write(file, session).IsOk());
		Result<EditorSession> read = SessionFile::Read(file);
		REQUIRE(read.IsOk());
		CHECK(read->Pid == 1234);
		CHECK(read->Port == 50000);
		CHECK(read->Token == *token);
#if !defined(MP_PLATFORM_WINDOWS)
		CHECK((std::filesystem::status(file).permissions() & (std::filesystem::perms::group_all | std::filesystem::perms::others_all)) == std::filesystem::perms::none);
#endif

		CHECK(SessionFile::TokensMatch("abc", "abc"));
		CHECK_FALSE(SessionFile::TokensMatch("abc", "abd"));
		CHECK_FALSE(SessionFile::TokensMatch("abc", "ab"));
		CHECK_FALSE(SessionFile::TokensMatch("abc", "abcd"));

		REQUIRE(FileSystem::WriteText(file, R"({"pid": 0, "port": 1, "token": "x"})").IsOk());
		CHECK(SessionFile::Read(file).IsError());
		REQUIRE(FileSystem::WriteText(file, R"({"fileVersion": 9, "pid": 1, "port": 1, "token": "x"})").IsOk());
		CHECK(SessionFile::Read(file).GetError().find("newer") != std::string::npos);
		REQUIRE(FileSystem::WriteText(file, "not json").IsOk());
		CHECK(SessionFile::Read(file).IsError());
	}

	TEST_CASE("Remote: platform services: secure random bytes, file locks, private writes, stdin and output files")
	{
		std::array<uint8_t, 64> first{};
		std::array<uint8_t, 64> second{};
		REQUIRE(Platform::GetSecureRandomBytes(first).IsOk());
		REQUIRE(Platform::GetSecureRandomBytes(second).IsOk());
		CHECK(first != second);

		Tests::TemporaryDirectory directory("MelaphyrePlatform");
		{
			Result<FileLock> lock = FileLock::TryAcquire(directory / "Lock");
			REQUIRE(lock.IsOk());
			CHECK(lock->IsHeld());
			CHECK(FileLock::TryAcquire(directory / "Lock").IsError()); // also within one process
			FileLock moved = std::move(*lock);
			CHECK(moved.IsHeld());
			CHECK_FALSE(lock->IsHeld());
			moved.Release();
			CHECK(FileLock::TryAcquire(directory / "Lock").IsOk());
		}

		REQUIRE(FileSystem::WriteTextAtomicPrivate(directory / "secret.txt", "token").IsOk());
		CHECK(FileSystem::ReadText(directory / "secret.txt").ValueOr(std::string()) == "token");
		REQUIRE(FileSystem::WriteTextAtomicPrivate(directory / "secret.txt", "token2").IsOk());
		CHECK(FileSystem::ReadText(directory / "secret.txt").ValueOr(std::string()) == "token2");

		ProcessRunOptions options;
		options.StandardInput = "line one\nline two\n";
		options.Timeout = std::chrono::seconds(60);
		Result<ProcessResult> echoed = Process::Run(Tests::GetExecutablePath(), { std::string(Tests::ChildProcessFlag), "stdin" }, options);
		REQUIRE(echoed.IsOk());
		CHECK(echoed->ExitCode == 0);
		CHECK(echoed->StdOut == "line one\nline two\n");
		// A child that does not read its input still finishes.
		options.StandardInput = std::string(4 * 1024 * 1024, 'x');
		Result<ProcessResult> ignored = Process::Run(Tests::GetExecutablePath(), { std::string(Tests::ChildProcessFlag), "0", "out", "err" }, options);
		REQUIRE(ignored.IsOk());
		CHECK(ignored->StdOut == "out");

		ProcessSpawnOptions spawn;
		spawn.OutputFile = directory / "child.log";
		Result<ProcessID> child = Process::Spawn(Tests::GetExecutablePath(), { std::string(Tests::ChildProcessFlag), "big", "10" }, spawn);
		REQUIRE(child.IsOk());
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
		while (Process::IsProcessAlive(*child) && std::chrono::steady_clock::now() < deadline)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		const std::string log = FileSystem::ReadText(spawn.OutputFile).ValueOr(std::string());
		CHECK(std::count(log.begin(), log.end(), 'o') == 10);
		CHECK(std::count(log.begin(), log.end(), 'e') == 10);
	}

	TEST_CASE("Remote: CLI parameters come from JSON, key=value pairs, files or stdin")
	{
		std::map<std::string, std::string> files = { { "params.json", R"({"name":"FromFile"})" } };
		CliParams::ReadFile readFile = [&files](const std::filesystem::path& path) -> Result<std::string> {
			const auto found = files.find(path.generic_string());
			if (found == files.end())
				return Error("no such file");
			return found->second;
		};
		CliParams::ReadInput readStdin = []() -> Result<std::string> { return std::string(R"({"name":"FromStdin"})"); };

		CHECK(*CliParams::Parse({}, readFile, readStdin) == Json::object());
		CHECK((*CliParams::Parse({ R"({"name":"A","position":[0,1,0]})" }, readFile, readStdin))["position"] == Json::array({ 0, 1, 0 }));
		CHECK((*CliParams::Parse({ "@params.json" }, readFile, readStdin))["name"] == "FromFile");
		CHECK((*CliParams::Parse({ "-" }, readFile, readStdin))["name"] == "FromStdin");

		const Expected<Json> pairs = CliParams::Parse({ "name=Player", "preset=Capsule", "position=[0,1,0]", "select=true", "values.Intensity=3", "values.Color=\"#FF0000\"", "count=007x" }, readFile, readStdin);
		REQUIRE(pairs.IsOk());
		CHECK(*pairs == Json::parse(R"({"name":"Player","preset":"Capsule","position":[0,1,0],"select":true,"values":{"Intensity":3,"Color":"#FF0000"},"count":"007x"})"));

		CHECK(CliParams::Parse({ "{bad" }, readFile, readStdin).GetError().Code == ErrorCode::InvalidParams);
		CHECK(CliParams::Parse({ "[1,2]" }, readFile, readStdin).IsError());
		CHECK(CliParams::Parse({ "@missing.json" }, readFile, readStdin).IsError());
		CHECK(CliParams::Parse({ "novalue" }, readFile, readStdin).IsError());
		CHECK(CliParams::Parse({ "a=1", "a=2" }, readFile, readStdin).IsError());
		CHECK(CliParams::Parse({ "a=1", "a.b=2" }, readFile, readStdin).IsError());
		CHECK(CliParams::Parse({ "a..b=1" }, readFile, readStdin).IsError());
	}

	TEST_CASE("Remote: the CLI says whether the editor it started is headless or a window")
	{
		CliMessages::StartedEditor started;
		started.Pid = 42;
		CHECK(CliMessages::DescribeStartedEditor(started) == "Started a headless editor (pid 42); it exits after 15 minutes without requests. Stop it with: melaphyre stop");

		// `start --gui` used to say "Started a headless editor" too; a window has no idle timeout.
		started.Windowed = true;
		CHECK(CliMessages::DescribeStartedEditor(started) == "Started the editor window (pid 42); it runs until its window is closed. Stop it from here with: melaphyre stop");

		// `new` names the project in the stop hint (the shell is usually outside it).
		started.CreatedProject = true;
		started.Project = "Games/My Game";
		CHECK(CliMessages::DescribeStartedEditor(started) == "Created the project and opened it in the editor window (pid 42); it runs until its window is closed. Stop it from here with: melaphyre stop --project \"Games/My Game\"");
		started.Windowed = false;
		CHECK(CliMessages::DescribeStartedEditor(started) == "Created the project and started a headless editor (pid 42); it exits after 15 minutes without requests. Stop it with: melaphyre stop --project \"Games/My Game\"");
		CHECK(CliMessages::HeadlessIdleTimeoutSeconds == 15 * 60);
	}

	TEST_CASE("Remote: batch files are editor.batch parameters with a version")
	{
		Expected<Json> params = BatchFile::ToBatchParams(R"({"fileVersion":1,"atomic":false,"steps":[{"method":"editor.info"}]})");
		REQUIRE(params.IsOk());
		CHECK_FALSE(params->contains("fileVersion"));
		CHECK(params->value("atomic", true) == false);
		CHECK(BatchFile::ToBatchParams(R"({"fileVersion":2,"steps":[]})").GetError().Message.find("newer") != std::string::npos);
		CHECK(BatchFile::ToBatchParams("[1]").IsError());
		CHECK(BatchFile::ToBatchParams("{oops").GetError().Code == ErrorCode::InvalidFile);
		CHECK(BatchFile::Load("Z:/does/not/exist.json").GetError().Code == ErrorCode::IoError);
	}
}
