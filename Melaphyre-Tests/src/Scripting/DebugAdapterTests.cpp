#include <doctest/doctest.h>

#include "Scripting/LuaDebuggerTestUtils.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Scripting/Debug/DebugAdapter.h"
#include "Melaphyre/Scripting/Debug/DebugAdapterFraming.h"
#include "Melaphyre/Scripting/Debug/DebugAdapterServer.h"

#include <nlohmann/json.hpp>

using namespace Melaphyre;
using namespace Melaphyre::Tests;
using Json = nlohmann::json;

// The Debug Adapter Protocol server (Docs/Design/LuaDebugger.md §8): a whole session through an
// in-memory transport, the framing, and one session over loopback TCP.

namespace {

	constexpr const char* CounterSource = R"lua(local Counter = {}
function Counter:OnStart()
	local x = 1
	x = x + 1
	self.x = x
end
return Counter
)lua";

	// A client: sends requests to the adapter and keeps everything it answers.
	class TestClient
	{
	public:
		explicit TestClient(DebugAdapterOptions options, IDebugAdapterHost* host = nullptr)
			: m_Adapter(std::move(options), [this](const std::string& text) { Received.push_back(Json::parse(text)); }, host)
		{
		}

		Json Request(const std::string& command, Json arguments = Json::object())
		{
			const int64_t sequence = m_NextSequence++;
			Json message = { { "seq", sequence }, { "type", "request" }, { "command", command }, { "arguments", std::move(arguments) } };
			m_Adapter.HandleMessage(message.dump());
			for (auto it = Received.rbegin(); it != Received.rend(); ++it)
			{
				if ((*it)["type"] == "response" && (*it)["request_seq"] == sequence)
					return *it;
			}
			FAIL("no response to " << command);
			return {};
		}

		std::vector<std::string> Events() const
		{
			std::vector<std::string> events;
			for (const Json& message : Received)
			{
				if (message["type"] == "event")
					events.push_back(message["event"].get<std::string>());
			}
			return events;
		}

		const Json* LastEvent(std::string_view name) const
		{
			for (auto it = Received.rbegin(); it != Received.rend(); ++it)
			{
				if ((*it)["type"] == "event" && (*it)["event"] == name)
					return &*it;
			}
			return nullptr;
		}

		DebugAdapter& GetAdapter() { return m_Adapter; }

		std::vector<Json> Received;
	private:
		DebugAdapter m_Adapter;
		int64_t m_NextSequence = 1;
	};

	class TerminateRecorder final : public IDebugAdapterHost
	{
	public:
		void TerminateDebuggee() override { Requests++; }
		int Requests = 0;
	};

	// Ends the debuggee the way the game player's stop loop can: by pumping the server again from inside
	// the adapter's handling of the request.
	class NestedPumpHost final : public IDebugAdapterHost
	{
	public:
		explicit NestedPumpHost(DebugAdapterServer& server)
			: m_Server(server)
		{
		}

		void TerminateDebuggee() override
		{
			Requests++;
			m_Server.Pump();
			ClientDuringNestedPump = m_Server.HasClient();
		}

		int Requests = 0;
		bool ClientDuringNestedPump = false;
	private:
		DebugAdapterServer& m_Server;
	};

}

TEST_CASE("DebugAdapter: framing splits, joins and rejects messages")
{
	DebugAdapterFraming framing(64);
	const std::string first = DebugAdapterFraming::Frame("{\"a\":1}");
	CHECK(first == "Content-Length: 7\r\n\r\n{\"a\":1}");
	const std::string second = DebugAdapterFraming::Frame("{\"b\":2}");
	const std::string stream = first + second;
	// Byte by byte: nothing until a message is complete.
	size_t messages = 0;
	for (char c : stream)
	{
		framing.Append(std::string_view(&c, 1));
		Result<std::optional<std::string>> next = framing.Next();
		REQUIRE(next.IsOk());
		if (*next)
			messages++;
	}
	CHECK(messages == 2);

	DebugAdapterFraming other;
	other.Append("X-Other: 1\r\ncontent-length: 2\r\n\r\n{}");
	Result<std::optional<std::string>> header = other.Next();
	REQUIRE(header.IsOk());
	REQUIRE(*header);
	CHECK(**header == "{}");

	DebugAdapterFraming missing;
	missing.Append("Type: x\r\n\r\n{}");
	CHECK(missing.Next().IsError());
	DebugAdapterFraming large(16);
	large.Append("Content-Length: 17\r\n\r\n");
	CHECK(large.Next().IsError());
	DebugAdapterFraming garbage;
	garbage.Append("Content-Length: x2\r\n\r\n{}");
	CHECK(garbage.Next().IsError());
	DebugAdapterFraming endless;
	endless.Append(std::string(DebugAdapterFraming::MaxHeaderBytes + 1, 'a'));
	CHECK(endless.Next().IsError());
}

TEST_CASE("DebugAdapter: maps script paths to the project's files and back")
{
	DebugAdapterOptions options;
	options.ProjectDirectory = std::filesystem::path("Project") / "Game";
	TestClient client(options);
	DebugAdapter& adapter = client.GetAdapter();
	const std::string file = adapter.ToClientPath("Assets/Scripts/Player.lua");
	CHECK(adapter.ToScriptPath(file) == std::optional<std::string>("Assets/Scripts/Player.lua"));
	CHECK(adapter.ToScriptPath("Project\\Game\\Assets\\Scripts\\A.lua") == std::optional<std::string>("Assets/Scripts/A.lua"));
	// A copy of the project elsewhere maps by its Assets folder; other files do not map.
	CHECK(adapter.ToScriptPath("D:/Elsewhere/Assets/B.lua") == std::optional<std::string>("Assets/B.lua"));
	CHECK_FALSE(adapter.ToScriptPath("D:/Elsewhere/Scripts/B.lua"));
}

TEST_CASE("DebugAdapter: a whole session through an in-memory transport")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	TerminateRecorder terminate;
	const AssetHandle script = fixture.AddScript("Counter", CounterSource);
	fixture.CreateEntityWithScripts("Hero", { script });
	const std::filesystem::path project = std::filesystem::path("Projects") / "Demo";
	DebugAdapterOptions options;
	options.ProjectDirectory = project;
	TestClient client(options, &terminate);
	const std::string file = client.GetAdapter().ToClientPath("Assets/Scripts/Counter.lua");

	Json initialize = client.Request("initialize", { { "adapterID", "melaphyre" }, { "linesStartAt1", true } });
	CHECK(initialize["success"] == true);
	CHECK(initialize["body"]["supportsConditionalBreakpoints"] == true);
	CHECK(initialize["body"]["supportsLogPoints"] == true);
	CHECK(initialize["body"]["exceptionBreakpointFilters"].size() == 2);
	CHECK(client.Events() == std::vector<std::string>{ "initialized" });
	CHECK(client.Request("attach")["success"] == true);

	Json breakpoints = client.Request("setBreakpoints", { { "source", { { "path", file } } }, { "breakpoints", Json::array({ { { "line", 3 } }, { { "line", 4 }, { "logMessage", "x is {x}" } }, { { "line", 99 } } }) } });
	REQUIRE(breakpoints["success"] == true);
	REQUIRE(breakpoints["body"]["breakpoints"].size() == 3);
	CHECK(breakpoints["body"]["breakpoints"][0]["verified"] == true);
	CHECK(breakpoints["body"]["breakpoints"][0]["line"] == 3);
	CHECK(breakpoints["body"]["breakpoints"][0]["source"]["path"] == file);
	CHECK(breakpoints["body"]["breakpoints"][2]["verified"] == false);
	CHECK(breakpoints["body"]["breakpoints"][2].contains("message"));
	// A file outside the project stays unverified.
	Json outside = client.Request("setBreakpoints", { { "source", { { "path", "C:/Other/readme.lua" } } }, { "breakpoints", Json::array({ { { "line", 1 } } }) } });
	CHECK(outside["body"]["breakpoints"][0]["verified"] == false);
	CHECK(client.Request("setExceptionBreakpoints", { { "filters", Json::array({ "uncaught" }) } })["success"] == true);
	CHECK(LuaDebugger::Get().GetExceptionFilters().Uncaught);
	CHECK(client.Request("configurationDone")["success"] == true);
	CHECK(client.GetAdapter().IsConfigured());
	Json threads = client.Request("threads");
	REQUIRE(threads["body"]["threads"].size() == 1);
	CHECK(threads["body"]["threads"][0]["id"] == 1);
	CHECK(client.Request("evaluate", { { "expression", "1" } })["success"] == false);

	Json stackTrace;
	Json scopes;
	Json locals;
	Json evaluate;
	Json setVariable;
	int stops = 0;
	host.SetHandler([&](LuaDebugger&, const LuaStopInfo& stop) {
		if (stops++ == 0)
		{
			stackTrace = client.Request("stackTrace", { { "threadId", stop.ThreadId }, { "startFrame", 0 }, { "levels", 20 } });
			const int64_t frame = stackTrace["body"]["stackFrames"][0]["id"].get<int64_t>();
			scopes = client.Request("scopes", { { "frameId", frame } });
			locals = client.Request("variables", { { "variablesReference", scopes["body"]["scopes"][0]["variablesReference"] } });
			evaluate = client.Request("evaluate", { { "expression", "x" }, { "frameId", frame }, { "context", "watch" } });
			client.Request("next", { { "threadId", stop.ThreadId } });
		}
		else
		{
			setVariable = client.Request("setVariable", { { "variablesReference", client.Request("scopes", { { "frameId", client.Request("stackTrace", { { "threadId", 1 } })["body"]["stackFrames"][0]["id"] } })["body"]["scopes"][0]["variablesReference"] }, { "name", "x" }, { "value", "41" } });
			client.Request("continue", { { "threadId", stop.ThreadId } });
		}
	});
	fixture.Step(1);
	CHECK(stops == 2);
	REQUIRE(stackTrace["success"] == true);
	CHECK(stackTrace["body"]["stackFrames"][0]["line"] == 3);
	CHECK(stackTrace["body"]["stackFrames"][0]["source"]["path"] == file);
	CHECK(stackTrace["body"]["stackFrames"][0]["name"] == "Counter:OnStart [Hero]");
	CHECK(stackTrace["body"]["totalFrames"] == 1);
	CHECK(scopes["body"]["scopes"][0]["name"] == "Locals");
	REQUIRE(locals["success"] == true);
	CHECK(locals["body"]["variables"][0]["name"] == "self");
	CHECK(evaluate["body"]["result"] == "nil");
	CHECK(setVariable["success"] == true);
	CHECK(setVariable["body"]["value"] == "41");

	// The events in order: the stop, its continuation by "next", the logpoint, the step's stop, the end.
	CHECK(client.Events() == std::vector<std::string>{ "initialized", "stopped", "continued", "output", "stopped", "continued" });
	const Json* output = client.LastEvent("output");
	REQUIRE(output);
	CHECK((*output)["body"]["output"] == "x is 1\n");
	const Json* stopped = client.LastEvent("stopped");
	REQUIRE(stopped);
	CHECK((*stopped)["body"]["reason"] == "step");
	CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Counter').x") == "42");

	// Source text through the protocol.
	Json source = client.Request("source", { { "source", { { "path", file } } } });
	REQUIRE(source["success"] == true);
	CHECK(source["body"]["content"].get<std::string>().find("Counter:OnStart") != std::string::npos);

	// Bad arguments are answered with errors that name the field.
	Json missing = client.Request("setBreakpoints", { { "breakpoints", Json::array() } });
	CHECK(missing["success"] == false);
	CHECK(missing["message"].get<std::string>().find("arguments.source.path") != std::string::npos);
	Json badLine = client.Request("setBreakpoints", { { "source", { { "path", file } } }, { "breakpoints", Json::array({ { { "line", "three" } } }) } });
	CHECK(badLine["message"].get<std::string>().find("breakpoints[0].line") != std::string::npos);
	Json noThread = client.Request("stackTrace");
	CHECK(noThread["message"].get<std::string>().find("arguments.threadId") != std::string::npos);
	CHECK(client.Request("stepIn", { { "threadId", 1 } })["success"] == false);
	CHECK(client.Request("frobnicate")["message"] == "the request 'frobnicate' is not supported");
	CHECK(client.Request("setExceptionBreakpoints", { { "filters", Json::array({ "sometimes" }) } })["success"] == false);
	const size_t before = client.Received.size();
	client.GetAdapter().HandleMessage("not json");
	REQUIRE(client.Received.size() == before + 1);
	CHECK(client.Received.back()["event"] == "output");

	// Pause while running, then disconnect: the pending pause is cancelled with the session's state.
	CHECK(client.Request("pause", { { "threadId", 1 } })["success"] == true);
	CHECK(LuaDebugger::Get().IsPauseRequested());
	CHECK(client.Request("disconnect", { { "terminateDebuggee", true } })["success"] == true);
	CHECK(client.GetAdapter().IsDisconnected());
	CHECK(terminate.Requests == 1);
	client.GetAdapter().SendTerminated(3);
	CHECK(client.Events().back() == "exited");
}

TEST_CASE("DebugAdapter: a session over loopback TCP")
{
	ScriptingFixture fixture;
	DebugAdapterServer server;
	NestedPumpHost host(server);
	server.SetHost(&host);
	DebugAdapterServerSpecification specification;
	REQUIRE(server.Start(specification).IsOk());
	REQUIRE(server.GetPort() != 0);
	const std::chrono::steady_clock::time_point started = server.GetLastActivity();

	Result<TcpStream> connected = TcpStream::Connect(server.GetPort(), std::chrono::milliseconds(2000));
	REQUIRE(connected.IsOk());
	TcpStream client = std::move(*connected);
	REQUIRE(client.Send(DebugAdapterFraming::Frame(R"({"seq":1,"type":"request","command":"initialize","arguments":{}})"), std::chrono::milliseconds(2000)).IsOk());

	// Bounded loops, no sleeps: the server waits for bytes, the client for answers.
	DebugAdapterFraming framing;
	std::vector<Json> received;
	auto exchange = [&](size_t wanted) {
		for (int round = 0; round < 500 && received.size() < wanted; round++)
		{
			server.WaitForWork(std::chrono::milliseconds(10));
			server.Pump();
			Result<std::optional<std::string>> bytes = client.Receive(std::chrono::milliseconds(10));
			if (bytes.IsError())
				break;
			if (*bytes)
				framing.Append(**bytes);
			for (Result<std::optional<std::string>> message = framing.Next(); message.IsOk() && *message; message = framing.Next())
				received.push_back(Json::parse(**message));
		}
	};
	exchange(2);
	REQUIRE(received.size() >= 2);
	CHECK(server.HasClient());
	// The connection and its message count as activity (a headless editor's idle timeout reads it).
	const bool active = server.GetLastActivity() > started;
	CHECK(active);
	CHECK(received[0]["command"] == "initialize");
	CHECK(received[0]["success"] == true);
	CHECK(received[1]["event"] == "initialized");
	CHECK(LuaDebugger::Get().IsSessionActive());

	// A second client is turned away while the first is connected.
	Result<TcpStream> second = TcpStream::Connect(server.GetPort(), std::chrono::milliseconds(2000));
	if (second.IsOk())
	{
		bool closed = false;
		for (int round = 0; round < 500 && !closed; round++)
		{
			server.Pump();
			Result<std::optional<std::string>> bytes = second->Receive(std::chrono::milliseconds(10));
			closed = bytes.IsError();
		}
		CHECK(closed);
	}

	// Ending the debuggee pumps the server again inside the request: the connection closes only once the
	// outer pump is done with the adapter.
	REQUIRE(client.Send(DebugAdapterFraming::Frame(R"({"seq":2,"type":"request","command":"disconnect","arguments":{"terminateDebuggee":true}})"), std::chrono::milliseconds(2000)).IsOk());
	exchange(3);
	REQUIRE(received.size() >= 3);
	CHECK(received[2]["command"] == "disconnect");
	CHECK(host.Requests == 1);
	CHECK(host.ClientDuringNestedPump);
	for (int round = 0; round < 500 && server.HasClient(); round++)
	{
		server.WaitForWork(std::chrono::milliseconds(10));
		server.Pump();
	}
	CHECK_FALSE(server.HasClient());
	CHECK_FALSE(LuaDebugger::Get().IsSessionActive());
	server.Stop();
	CHECK_FALSE(server.IsRunning());
}

TEST_CASE("DebugAdapter: breakpoints set in the editor reach the client as events, its own do not")
{
	ScriptingFixture fixture;
	TestDebugHost host;
	fixture.AddScript("Counter", CounterSource);
	DebugAdapterOptions options;
	options.ProjectDirectory = std::filesystem::path("Projects") / "Demo";
	TestClient client(options);
	const std::string file = client.GetAdapter().ToClientPath("Assets/Scripts/Counter.lua");
	client.Request("initialize", { { "adapterID", "melaphyre" } });
	client.Request("attach");
	auto breakpointEvents = [&] {
		std::vector<Json> events;
		for (const Json& message : client.Received)
		{
			if (message["type"] == "event" && message["event"] == "breakpoint")
				events.push_back(message["body"]);
		}
		return events;
	};

	Json own = client.Request("setBreakpoints", { { "source", { { "path", file } } }, { "breakpoints", Json::array({ { { "line", 3 } } }) } });
	REQUIRE(own["success"] == true);
	const Json ownId = own["body"]["breakpoints"][0]["id"];
	CHECK(breakpointEvents().empty());

	// The editor sets the script's list (its gutter, debug.setBreakpoints): line 3 again, line 4 new.
	const std::vector<LuaBreakpointRequest> fromEditor = { LuaBreakpointRequest{ 3 }, LuaBreakpointRequest{ 4 } };
	REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Counter.lua", fromEditor).IsOk());
	std::vector<Json> events = breakpointEvents();
	REQUIRE(events.size() == 1);
	CHECK(events[0]["reason"] == "new");
	CHECK(events[0]["breakpoint"]["line"] == 4);
	CHECK(events[0]["breakpoint"]["source"]["path"] == file);
	// Then drops line 3: the client hears of the id it knows.
	REQUIRE(LuaDebugger::Get().SetBreakpoints("Assets/Scripts/Counter.lua", std::span(fromEditor).subspan(1)).IsOk());
	events = breakpointEvents();
	REQUIRE(events.size() == 2);
	CHECK(events[1]["reason"] == "removed");
	CHECK(events[1]["breakpoint"]["id"] == ownId);

	// A list longer than a script takes is refused, like debug.setBreakpoints refuses it.
	Json many = Json::array();
	for (int i = 0; i < 1001; i++)
		many.push_back({ { "line", 3 } });
	Json refused = client.Request("setBreakpoints", { { "source", { { "path", file } } }, { "breakpoints", many } });
	CHECK(refused["success"] == false);
	CHECK(refused["message"].get<std::string>().find("at most 1000") != std::string::npos);
}
