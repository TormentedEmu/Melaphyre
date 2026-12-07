#pragma once

#include "Commands/CommandSpec.h"
#include "Remote/JsonRpc.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Result.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Melaphyre {

	struct RpcServerSpecification
	{
		uint16_t Port = 0; // 0: an ephemeral port
		std::string Token; // clients authenticate with it (session.authenticate)
		size_t MaxMessageBytes = 32ull * 1024 * 1024;
		uint32_t MaxConnections = 8;
		uint32_t MaxQueuedRequests = 256; // per connection, counting each request of a batch
		uint32_t MaxBatchRequests = 1000;
		size_t MaxUnauthenticatedMessageBytes = 64 * 1024;
		std::chrono::milliseconds AuthenticationTimeout{ 10000 };
		// Returned by session.authenticate (a "connectionId" is added).
		Json AuthenticateResult = Json::object();
	};

	// The JSON-RPC 2.0 server of the editor (Docs/Design/RemoteControl.md §6): newline-delimited
	// messages over TCP on 127.0.0.1, one reader and one writer thread per connection, requests
	// executed on the main thread by Pump() in arrival order (connections served round-robin).
	//
	// Every connection must authenticate first ("session.authenticate" with the token); anything else
	// gets Unauthorized and the connection is closed, as is a connection that starts like an HTTP
	// request or does not authenticate in time. "session.ping" is answered by the reader thread.
	class RpcServer
	{
	public:
		// Executes one request on the main thread and returns its result, or an error. `deferred` is
		// offered for single requests with an id: a handler that answers later puts a CommandAnswer there
		// (the returned result is then not sent; the answer is, when it completes).
		using Dispatcher = std::function<CommandResult(const RpcRequest& request, Ref<CommandAnswer>* deferred)>;

		RpcServer() = default;
		~RpcServer();

		RpcServer(const RpcServer&) = delete;
		RpcServer& operator=(const RpcServer&) = delete;

		Result<void> Start(const RpcServerSpecification& specification);
		// Closes the listener, answers queued requests with Cancelled, sends what is pending and closes
		// every connection.
		void Stop();
		bool IsRunning() const { return m_Running; }
		uint16_t GetPort() const { return m_Port; }

		// Main thread: executes queued requests until none is left or `budget` is used up (checked
		// between requests); returns the number executed.
		size_t Pump(const Dispatcher& dispatcher, std::chrono::milliseconds budget = std::chrono::milliseconds::max());
		// Blocks until a request is queued, Wake() is called or `timeout` passes.
		void WaitForWork(std::chrono::milliseconds timeout);
		void Wake();

		// Answers every single request still being executed (the Lua debugger stopped the game inside it:
		// its client would otherwise wait for the whole stop) with `error`; their own results, when they
		// finish later, are dropped. Batches are answered when they finish. Main thread.
		void AnswerInFlight(const CommandError& error);
		// Deferred answers not yet sent.
		size_t GetDeferredCount() const;

		size_t GetConnectionCount() const;
		// When the last line was received or a connection opened or closed (idle timeouts).
		std::chrono::steady_clock::time_point GetLastActivity() const;
	private:
		struct Connection;

		// A single request being executed (on the main thread's stack: Pump may nest while the game is
		// stopped in the debugger).
		struct InFlight
		{
			std::weak_ptr<Connection> Target;
			Json Id;
			bool Answered = false;
		};
		class InFlightScope;

		void AcceptLoop();
		void ReadLoop(const std::shared_ptr<Connection>& connection);
		void WriteLoop(const std::shared_ptr<Connection>& connection);
		void HandleLine(const std::shared_ptr<Connection>& connection, std::string_view line, bool& closeAfter);
		void Send(const std::shared_ptr<Connection>& connection, const Json& message);
		void CloseConnection(const std::shared_ptr<Connection>& connection);
		void ReapFinished();
		void Touch();
	private:
		RpcServerSpecification m_Specification;
		TcpListener m_Listener;
		uint16_t m_Port = 0;
		std::atomic<bool> m_Running = false;
		std::atomic<bool> m_Stopping = false;
		std::thread m_Acceptor;

		mutable std::mutex m_Mutex; // guards the connection list, the queues and the activity time
		std::condition_variable m_WorkSignal;
		bool m_WakeRequested = false;
		std::vector<std::shared_ptr<Connection>> m_Connections;
		size_t m_NextServed = 0; // round-robin position
		uint64_t m_NextConnectionID = 1;
		std::chrono::steady_clock::time_point m_LastActivity = std::chrono::steady_clock::now();

		std::vector<InFlight*> m_InFlight;                 // main thread only, innermost last
		std::vector<Ref<CommandAnswer>> m_DeferredAnswers; // main thread only
	};

}
