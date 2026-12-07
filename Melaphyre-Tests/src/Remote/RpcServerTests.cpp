#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Remote/EditorRemote.h"
#include "Remote/RpcClient.h"
#include "Remote/RpcServer.h"

#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

#include <atomic>
#include <thread>

// The JSON-RPC server over real loopback sockets: authentication, malformed and oversized messages,
// batches, notifications, connection limits, concurrent clients, and the editor's remote host.

using namespace Melaphyre;

namespace {

	constexpr std::chrono::seconds Timeout{ 20 };
	constexpr std::string_view Token = "0123456789abcdef";

	// A server whose requests are pumped on a background thread by an echo dispatcher.
	class EchoServer
	{
	public:
		explicit EchoServer(RpcServerSpecification specification = {})
		{
			specification.Token = std::string(Token);
			specification.AuthenticateResult = Json{ { "protocolVersion", 1 } };
			REQUIRE(m_Server.Start(specification).IsOk());
			m_Pump = std::thread([this] {
				while (!m_Stop)
				{
					m_Server.WaitForWork(std::chrono::milliseconds(20));
					m_Server.Pump([this](const RpcRequest& request, Ref<CommandAnswer>*) -> CommandResult {
						m_Executed++;
						if (request.Method == "fail")
							return CommandError::Make(ErrorCode::EntityNotFound, "nothing here");
						return Json{ { "method", request.Method }, { "params", request.Params } };
					});
				}
			});
		}

		~EchoServer()
		{
			m_Stop = true;
			m_Pump.join();
			m_Server.Stop();
		}

		uint16_t GetPort() const { return m_Server.GetPort(); }
		RpcServer& GetServer() { return m_Server; }
		int GetExecuted() const { return m_Executed; }
	private:
		RpcServer m_Server;
		std::thread m_Pump;
		std::atomic<bool> m_Stop = false;
		std::atomic<int> m_Executed = 0;
	};

	TcpStream ConnectRaw(uint16_t port)
	{
		Result<TcpStream> stream = TcpStream::Connect(port, Timeout);
		REQUIRE(stream.IsOk());
		return std::move(*stream);
	}

	Json ReceiveJson(TcpStream& stream)
	{
		Result<std::optional<std::string>> line = stream.ReceiveLine(Timeout);
		REQUIRE(line.IsOk());
		REQUIRE(line->has_value());
		Result<Json> json = JsonUtils::Parse(**line);
		REQUIRE(json.IsOk());
		return *json;
	}

	void Authenticate(TcpStream& stream)
	{
		REQUIRE(stream.SendLine(JsonUtils::Dump(JsonRpc::MakeRequest(0, "session.authenticate", Json{ { "token", std::string(Token) } })), Timeout).IsOk());
		const Json response = ReceiveJson(stream);
		REQUIRE(response.contains("result"));
		CHECK(response["result"]["protocolVersion"] == 1);
		CHECK(response["result"]["connectionId"].get<std::string>().starts_with("c"));
	}

	// The server closed the connection: reading fails (instead of timing out).
	bool IsClosedByPeer(TcpStream& stream)
	{
		Result<std::optional<std::string>> line = stream.ReceiveLine(Timeout);
		return line.IsError();
	}

}

TEST_SUITE("Remote")
{
	TEST_CASE("Remote: clients authenticate first, wrong tokens and other requests are refused")
	{
		EchoServer server;
		Result<RpcClient> client = RpcClient::Connect(server.GetPort(), Token, "test", Timeout);
		REQUIRE(client.IsOk());
		RpcCallResult echoed = client->Call("entity.create", Json{ { "name", "A" } }, Timeout);
		REQUIRE(echoed.Failure == RpcFailure::None);
		CHECK(echoed.Response.Result["params"]["name"] == "A");
		echoed = client->Call("fail", Json::object(), Timeout);
		REQUIRE_FALSE(echoed.Response.IsOk());
		CHECK(echoed.Response.Error->Code == ErrorCode::EntityNotFound);
		CHECK(client->Call("session.ping", Json::object(), Timeout).Response.IsOk());

		Result<RpcClient> wrong = RpcClient::Connect(server.GetPort(), "not the token", "test", Timeout);
		REQUIRE(wrong.IsError());
		CHECK(wrong.GetError().find("Invalid session token") != std::string::npos);

		TcpStream early = ConnectRaw(server.GetPort());
		REQUIRE(early.SendLine(JsonUtils::Dump(JsonRpc::MakeRequest(1, "editor.info", Json::object())), Timeout).IsOk());
		const Json refused = ReceiveJson(early);
		CHECK(refused["error"]["code"] == 1001);
		CHECK(refused["id"] == 1);
		CHECK(IsClosedByPeer(early));

		// Something that looks like an HTTP request (a browser) is closed without an answer.
		TcpStream browser = ConnectRaw(server.GetPort());
		REQUIRE(browser.Send("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", Timeout).IsOk());
		CHECK(IsClosedByPeer(browser));
		CHECK(server.GetExecuted() == 2);
	}

	TEST_CASE("Remote: malformed messages get errors and the connection keeps working")
	{
		RpcServerSpecification specification;
		specification.MaxMessageBytes = 2048;
		EchoServer server(specification);
		TcpStream stream = ConnectRaw(server.GetPort());
		Authenticate(stream);

		REQUIRE(stream.SendLine("{\"jsonrpc\":\"2.0\",", Timeout).IsOk());
		Json response = ReceiveJson(stream);
		CHECK(response["error"]["code"] == -32700);
		CHECK(response["id"].is_null());

		REQUIRE(stream.SendLine(R"({"id":5,"method":"x"})", Timeout).IsOk());
		response = ReceiveJson(stream);
		CHECK(response["error"]["code"] == -32600);
		CHECK(response["id"] == 5);

		REQUIRE(stream.SendLine(std::string(4000, 'x'), Timeout).IsOk());
		response = ReceiveJson(stream);
		CHECK(response["error"]["code"] == -32600);
		CHECK(response["error"]["data"]["reason"].get<std::string>().find("exceeds 2048 bytes") != std::string::npos);

		// A notification runs without an answer; the next request is answered.
		REQUIRE(stream.SendLine(R"({"jsonrpc":"2.0","method":"note"})", Timeout).IsOk());
		REQUIRE(stream.SendLine(R"({"jsonrpc":"2.0","id":"after","method":"echo"})", Timeout).IsOk());
		response = ReceiveJson(stream);
		CHECK(response["id"] == "after");

		// Batches answer every request with an id, in order.
		REQUIRE(stream.SendLine(R"([{"jsonrpc":"2.0","id":1,"method":"a"},{"jsonrpc":"2.0","method":"b"},{"jsonrpc":"2.0","id":2,"method":"fail"},{"bad":true}])", Timeout).IsOk());
		response = ReceiveJson(stream);
		REQUIRE(response.is_array());
		REQUIRE(response.size() == 3);
		CHECK(response[0]["result"]["method"] == "a");
		CHECK(response[1]["error"]["code"] == 1101);
		CHECK(response[2]["error"]["code"] == -32600);

		// Batches have a size limit (on a server with the default message size); an unknown session
		// method names the supported ones.
		EchoServer roomy;
		TcpStream other = ConnectRaw(roomy.GetPort());
		Authenticate(other);
		std::string batch = "[";
		for (int index = 0; index < 1001; index++)
			batch += fmt::format("{}{{\"jsonrpc\":\"2.0\",\"id\":{},\"method\":\"a\"}}", index == 0 ? "" : ",", index);
		batch += "]";
		REQUIRE(other.SendLine(batch, Timeout).IsOk());
		response = ReceiveJson(other);
		CHECK(response["error"]["code"] == -32600);
		CHECK(response["error"]["message"].get<std::string>().find("at most 1000") != std::string::npos);
		REQUIRE(other.SendLine(R"({"jsonrpc":"2.0","id":7,"method":"session.subscribe"})", Timeout).IsOk());
		response = ReceiveJson(other);
		CHECK(response["error"]["code"] == -32601);
		CHECK(response["error"]["message"].get<std::string>().find("session.ping") != std::string::npos);
	}

	TEST_CASE("Remote: unauthenticated clients get small messages and a deadline that trickling cannot extend")
	{
		RpcServerSpecification specification;
		specification.AuthenticationTimeout = std::chrono::milliseconds(300);
		EchoServer server(specification);

		// Over the pre-authentication limit (64 KiB): refused and closed.
		// The server closes with unread input, so the OS may reset the connection before the error
		// line arrives: either the error and then the close, or the reset.
		TcpStream big = ConnectRaw(server.GetPort());
		static_cast<void>(big.SendLine(std::string(100 * 1024, 'x'), Timeout));
		Result<std::optional<std::string>> answer = big.ReceiveLine(Timeout);
		if (answer.IsOk())
		{
			REQUIRE(answer->has_value());
			Result<Json> refused = JsonUtils::Parse(**answer);
			REQUIRE(refused.IsOk());
			CHECK((*refused)["error"]["code"] == -32600);
			CHECK((*refused)["error"]["data"]["reason"].get<std::string>().find("exceeds 65536 bytes") != std::string::npos);
			CHECK(IsClosedByPeer(big));
		}

		// Empty lines every 20 ms keep data flowing but do not authenticate: closed at the deadline.
		TcpStream trickle = ConnectRaw(server.GetPort());
		const auto start = std::chrono::steady_clock::now();
		bool closed = false;
		while (!closed && std::chrono::steady_clock::now() - start < Timeout)
		{
			closed = trickle.Send("\n", Timeout).IsError() || !trickle.IsOpen();
			if (!closed)
			{
				Result<std::optional<std::string>> line = trickle.ReceiveLine(std::chrono::milliseconds(20));
				closed = line.IsError();
			}
		}
		CHECK(closed);
		CHECK(server.GetExecuted() == 0);

		// An empty token would let anyone in: the server refuses to start.
		RpcServer unguarded;
		CHECK(unguarded.Start(RpcServerSpecification{}).IsError());
	}

	TEST_CASE("Remote: concurrent clients get their own answers, the connection limit refuses extras")
	{
		RpcServerSpecification specification;
		specification.MaxConnections = 4;
		EchoServer server(specification);

		std::atomic<int> mismatches = 0;
		std::vector<std::thread> clients;
		for (int index = 0; index < 4; index++)
		{
			clients.emplace_back([&, index] {
				Result<RpcClient> client = RpcClient::Connect(server.GetPort(), Token, "test", Timeout);
				if (client.IsError())
				{
					mismatches++;
					return;
				}
				for (int call = 0; call < 25; call++)
				{
					RpcCallResult result = client->Call("echo", Json{ { "client", index }, { "call", call } }, Timeout);
					if (result.Failure != RpcFailure::None || result.Response.Result["params"]["client"] != index || result.Response.Result["params"]["call"] != call)
						mismatches++;
				}
			});
		}
		for (std::thread& client : clients)
			client.join();
		CHECK(mismatches == 0);
		CHECK(server.GetExecuted() == 100);

		// The clients above closed, but their server threads may still count them for a moment:
		// wait until none remain before taking every slot.
		const auto deadline = std::chrono::steady_clock::now() + Timeout;
		while (server.GetServer().GetConnectionCount() > 0 && std::chrono::steady_clock::now() < deadline)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		REQUIRE(server.GetServer().GetConnectionCount() == 0);
		std::vector<RpcClient> held;
		for (int index = 0; index < 4; index++)
		{
			Result<RpcClient> client = RpcClient::Connect(server.GetPort(), Token, "test", Timeout);
			REQUIRE(client.IsOk());
			held.push_back(std::move(*client));
		}
		TcpStream extra = ConnectRaw(server.GetPort());
		const Json refused = ReceiveJson(extra);
		CHECK(refused["error"]["code"] == 1004);
		CHECK(IsClosedByPeer(extra));
		CHECK(held.front().Call("echo", Json::object(), Timeout).Response.IsOk());
	}

	TEST_CASE("Remote: stopping the server disconnects its clients")
	{
		auto server = std::make_unique<EchoServer>();
		Result<RpcClient> client = RpcClient::Connect(server->GetPort(), Token, "test", Timeout);
		REQUIRE(client.IsOk());
		server.reset();
		CHECK(client->Call("echo", Json::object(), Timeout).Failure == RpcFailure::Disconnected);
	}

	TEST_CASE("Remote: the editor's remote host locks the project, writes the session file and runs commands")
	{
		Tests::EditorFixture fixture;
		EditorRemote remote(fixture.GetRegistry(), fixture.GetEditor());
		REQUIRE_FALSE(remote.Start(EditorRemoteSpecification{}).has_value());
		const std::filesystem::path sessionFile = SessionFile::GetPath(fixture.GetProjectDirectory());
		Result<EditorSession> session = SessionFile::Read(sessionFile);
		REQUIRE(session.IsOk());
		CHECK(session->Pid == Process::GetCurrentProcessID());
		CHECK(session->Port == remote.GetPort());
		CHECK(session->Token == remote.GetToken());

		// A second editor cannot lock the project.
		const Expected<FileLock> second = EditorRemote::LockProject(fixture.GetProjectDirectory());
		REQUIRE_FALSE(second.IsOk());
		CHECK(second.GetError().Code == ErrorCode::Locked);
		CHECK(second.GetError().Message.find(std::to_string(Process::GetCurrentProcessID())) != std::string::npos);

		// A client on another thread; the registry runs on this one.
		std::atomic<bool> done = false;
		Json created;
		Json missing;
		std::thread client([&] {
			Result<RpcClient> connection = RpcClient::Connect(session->Port, session->Token, "test", Timeout);
			if (connection.IsOk())
			{
				created = connection->Call("entity.create", Json{ { "name", "Remote" } }, Timeout).Response.Result;
				RpcCallResult failed = connection->Call("entity.get", Json{ { "entity", "Nobody" } }, Timeout);
				missing = failed.Response.Error ? failed.Response.Error->ToJson() : Json(nullptr);
			}
			done = true;
		});
		const auto deadline = std::chrono::steady_clock::now() + Timeout;
		while (!done && std::chrono::steady_clock::now() < deadline)
		{
			remote.GetServer().WaitForWork(std::chrono::milliseconds(20));
			remote.Pump();
		}
		client.join();
		CHECK(created["name"] == "Remote");
		CHECK(missing["data"]["name"] == "EntityNotFound");
		CHECK(fixture.Call("entity.find", Json{ { "name", "Remote" } })["total"] == 1);

		// Opening another project moves the lock and the session file.
		const std::filesystem::path otherProject = fixture.GetTemporaryDirectory() / "Other";
		fixture.Call("project.create", Json{ { "path", otherProject.generic_string() }, { "unsavedChanges", "discard" } });
		CHECK_FALSE(FileSystem::Exists(sessionFile));
		CHECK(FileSystem::Exists(SessionFile::GetPath(otherProject)));
		CHECK(EditorRemote::LockProject(fixture.GetProjectDirectory()).IsOk());

		remote.Stop();
		CHECK_FALSE(FileSystem::Exists(SessionFile::GetPath(otherProject)));
		CHECK(EditorRemote::LockProject(otherProject).IsOk());
	}

	TEST_CASE("Remote: remote control paused by the user answers Busy and records recent commands")
	{
		Tests::EditorFixture fixture;
		EditorRemote remote(fixture.GetRegistry(), fixture.GetEditor());
		REQUIRE_FALSE(remote.Start(EditorRemoteSpecification{}).has_value());
		remote.SetPaused(true);
		CHECK(remote.IsPaused());

		std::atomic<bool> done = false;
		Json info;
		Json refused;
		std::thread client([&] {
			Result<RpcClient> connection = RpcClient::Connect(remote.GetPort(), remote.GetToken(), "test", Timeout);
			if (connection.IsOk())
			{
				info = connection->Call("editor.info", Json::object(), Timeout).Response.Result;
				RpcCallResult failed = connection->Call("entity.create", Json{ { "name", "Refused" } }, Timeout);
				refused = failed.Response.Error ? failed.Response.Error->ToJson() : Json(nullptr);
			}
			done = true;
		});
		const auto deadline = std::chrono::steady_clock::now() + Timeout;
		while (!done && std::chrono::steady_clock::now() < deadline)
		{
			remote.GetServer().WaitForWork(std::chrono::milliseconds(20));
			remote.Pump();
		}
		client.join();
		CHECK(info.contains("editorVersion")); // editor.info still answers
		CHECK(refused["data"]["name"] == "Busy");
		CHECK(refused["data"]["reason"] == "Remote control paused by the user");
		CHECK(fixture.Call("entity.find", Json{ { "name", "Refused" } })["total"] == 0);
		REQUIRE(remote.GetRecentCommands().size() == 1);
		CHECK(remote.GetRecentCommands().back() == "editor.info");
		CHECK(remote.GetCommandCount() == 1);
		remote.Stop();
	}

	TEST_CASE("Remote: the status bar keeps the last five remote commands, cut to 64 bytes, and resumes after a pause")
	{
		Tests::EditorFixture fixture;
		EditorRemote remote(fixture.GetRegistry(), fixture.GetEditor());
		REQUIRE_FALSE(remote.Start(EditorRemoteSpecification{}).has_value());

		// Seven calls: the oldest two leave the list. A client chooses method names, so a long unknown
		// one is kept cut (at a character boundary: "é" is two bytes and must not be split).
		const std::string longName = std::string(63, 'x') + "\xC3\xA9" + std::string(40, 'y');
		std::atomic<bool> done = false;
		Json refused;
		Json created;
		std::atomic<int> phase = 0;
		const auto deadline = std::chrono::steady_clock::now() + Timeout;
		// The client waits for the main thread to pause (phase 2) and resume (phase 4) remote control.
		auto waitFor = [&](int value) {
			while (phase != value && std::chrono::steady_clock::now() < deadline)
				std::this_thread::yield();
		};
		std::thread client([&] {
			Result<RpcClient> connection = RpcClient::Connect(remote.GetPort(), remote.GetToken(), "test", Timeout);
			if (connection.IsOk())
			{
				for (int i = 0; i < 6; i++)
					connection->Call("editor.info", Json::object(), Timeout);
				connection->Call(longName, Json::object(), Timeout);
				phase = 1;
				waitFor(2);
				RpcCallResult failed = connection->Call("entity.create", Json{ { "name", "Refused" } }, Timeout);
				refused = failed.Response.Error ? failed.Response.Error->ToJson() : Json(nullptr);
				phase = 3;
				waitFor(4);
				created = connection->Call("entity.create", Json{ { "name", "Resumed" } }, Timeout).Response.Result;
			}
			done = true;
		});
		while (!done && std::chrono::steady_clock::now() < deadline)
		{
			remote.GetServer().WaitForWork(std::chrono::milliseconds(20));
			remote.Pump();
			if (phase == 1)
			{
				remote.SetPaused(true);
				phase = 2;
			}
			else if (phase == 3)
			{
				remote.SetPaused(false);
				phase = 4;
			}
		}
		client.join();

		REQUIRE(remote.GetRecentCommands().size() == EditorRemote::MaxRecentCommands);
		CHECK(remote.GetCommandCount() == 8); // six editor.info, the long name, the resumed entity.create
		const std::string& cut = remote.GetRecentCommands()[3];
		CHECK(cut == std::string(63, 'x'));
		CHECK(cut.size() <= EditorRemote::MaxRecentCommandLength);
		CHECK(remote.GetRecentCommands().back() == "entity.create");
		CHECK(remote.GetRecentCommands().front() == "editor.info");
		CHECK(refused["data"]["name"] == "Busy");
		CHECK(created["name"] == "Resumed");
		CHECK(fixture.Call("entity.find", Json{ { "name", "Refused" } })["total"] == 0);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Resumed" } })["total"] == 1);
		remote.Stop();
	}

	TEST_CASE("Remote: a request answered early drops its own result, and a deferred answer is sent when it completes")
	{
		RpcServer server;
		RpcServerSpecification specification;
		specification.Token = std::string(Token);
		specification.AuthenticateResult = Json{ { "protocolVersion", 1 } };
		REQUIRE(server.Start(specification).IsOk());
		TcpStream stream = ConnectRaw(server.GetPort());
		Authenticate(stream);

		Ref<CommandAnswer> parked;
		auto dispatcher = [&](const RpcRequest& request, Ref<CommandAnswer>* deferred) -> CommandResult {
			if (request.Method == "early")
			{
				// What the editor does when the game stops in the Lua debugger inside a command.
				server.AnswerInFlight(CommandError::Make(ErrorCode::DebuggerStopped, "stopped while running"));
				return Json{ { "late", true } };
			}
			if (request.Method == "later" && deferred)
			{
				parked = CreateRef<CommandAnswer>();
				*deferred = parked;
				return Json{ { "ignored", true } };
			}
			return Json{ { "method", request.Method } };
		};
		auto pumpOnce = [&] {
			server.WaitForWork(Timeout);
			server.Pump(dispatcher);
		};

		REQUIRE(stream.SendLine(JsonUtils::Dump(JsonRpc::MakeRequest(1, "early", Json::object())), Timeout).IsOk());
		pumpOnce();
		const Json early = ReceiveJson(stream);
		CHECK(early["id"] == 1);
		CHECK(early["error"]["code"] == 1403);
		// Only that answer was sent: the next response is the next request's.
		REQUIRE(stream.SendLine(JsonUtils::Dump(JsonRpc::MakeRequest(2, "echo", Json::object())), Timeout).IsOk());
		pumpOnce();
		CHECK(ReceiveJson(stream)["id"] == 2);

		REQUIRE(stream.SendLine(JsonUtils::Dump(JsonRpc::MakeRequest(3, "later", Json::object())), Timeout).IsOk());
		pumpOnce();
		REQUIRE(parked);
		CHECK(server.GetDeferredCount() == 1);
		// Other requests are answered meanwhile.
		REQUIRE(stream.SendLine(JsonUtils::Dump(JsonRpc::MakeRequest(4, "echo", Json::object())), Timeout).IsOk());
		pumpOnce();
		CHECK(ReceiveJson(stream)["id"] == 4);
		parked->Complete(Json{ { "stopped", true } });
		const Json later = ReceiveJson(stream);
		CHECK(later["id"] == 3);
		CHECK(later["result"]["stopped"] == true);
		CHECK(server.GetDeferredCount() == 0);
		// A second completion is ignored.
		parked->Complete(Json{ { "stopped", false } });

		// Batches are answered as a whole, never early or deferred.
		REQUIRE(stream.SendLine("[" + JsonUtils::Dump(JsonRpc::MakeRequest(5, "later", Json::object())) + "]", Timeout).IsOk());
		pumpOnce();
		const Json batch = ReceiveJson(stream);
		REQUIRE(batch.is_array());
		CHECK(batch[0]["result"]["method"] == "later");
		server.Stop();
	}
}
