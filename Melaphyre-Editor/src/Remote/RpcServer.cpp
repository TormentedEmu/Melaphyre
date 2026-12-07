#include "RpcServer.h"

#include "Remote/LineFramer.h"
#include "Remote/SessionFile.h"

#include "Melaphyre/Core/Log.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr std::chrono::milliseconds PollInterval{ 100 };
		constexpr std::chrono::seconds SendTimeout{ 30 };
		// How long a closing connection may take to deliver what is queued (Stop() waits for it).
		constexpr std::chrono::seconds ClosingGracePeriod{ 2 };
		constexpr size_t MaxOutboundBytes = 256ull * 1024 * 1024;

		bool LooksLikeHttp(std::string_view line)
		{
			for (std::string_view method : { "GET ", "POST ", "PUT ", "HEAD ", "OPTIONS ", "DELETE ", "PATCH ", "CONNECT ", "TRACE " })
			{
				if (line.starts_with(method))
					return true;
			}
			return false;
		}

	}

	class RpcServer::InFlightScope
	{
	public:
		InFlightScope(std::vector<InFlight*>& list, InFlight* request)
			: m_List(list), m_Request(request)
		{
			if (m_Request)
				m_List.push_back(m_Request);
		}

		~InFlightScope()
		{
			if (m_Request)
				std::erase(m_List, m_Request);
		}

		InFlightScope(const InFlightScope&) = delete;
		InFlightScope& operator=(const InFlightScope&) = delete;
	private:
		std::vector<InFlight*>& m_List;
		InFlight* m_Request = nullptr;
	};

	struct RpcServer::Connection
	{
		uint64_t ID = 0;
		TcpStream Stream;
		std::thread Reader;
		std::thread Writer;
		std::atomic<bool> Authenticated = false;
		std::atomic<bool> ReaderDone = false;
		std::atomic<bool> WriterDone = false;

		std::mutex OutboundMutex;
		std::condition_variable OutboundSignal;
		std::deque<std::string> Outbound;
		size_t OutboundBytes = 0;
		bool Closing = false; // the writer sends what is queued (until ClosingDeadline), then shuts the stream down
		std::chrono::steady_clock::time_point ClosingDeadline;

		std::deque<RpcMessage> Inbound; // guarded by RpcServer::m_Mutex
		size_t InboundRequests = 0; // requests in Inbound (a batch counts each); guarded by m_Mutex

		// Under OutboundMutex.
		void BeginClosing()
		{
			if (!Closing)
				ClosingDeadline = std::chrono::steady_clock::now() + ClosingGracePeriod;
			Closing = true;
		}
	};

	RpcServer::~RpcServer()
	{
		Stop();
	}

	Result<void> RpcServer::Start(const RpcServerSpecification& specification)
	{
		if (m_Running)
			return Error("the RPC server is already running");
		if (specification.Token.empty())
			return Error("the RPC server needs a session token");
		Result<TcpListener> listener = TcpListener::Listen(specification.Port);
		if (listener.IsError())
			return Error(listener.GetError());
		m_Specification = specification;
		m_Listener = std::move(*listener);
		m_Port = m_Listener.GetPort();
		m_Stopping = false;
		m_Running = true;
		Touch();
		try
		{
			m_Acceptor = std::thread([this] { AcceptLoop(); });
		}
		catch (const std::system_error& error)
		{
			m_Listener.Close();
			m_Running = false;
			return Error("cannot start the RPC server thread: {}", error.what());
		}
		return {};
	}

	void RpcServer::Stop()
	{
		if (!m_Running)
			return;
		m_Stopping = true;
		if (m_Acceptor.joinable())
			m_Acceptor.join();
		m_Listener.Close();

		// Deferred answers that complete later have nobody to send them to.
		for (const Ref<CommandAnswer>& answer : m_DeferredAnswers)
			answer->SetCallback(nullptr);
		m_DeferredAnswers.clear();

		std::vector<std::shared_ptr<Connection>> connections;
		std::vector<std::pair<std::shared_ptr<Connection>, Json>> cancellations;
		{
			std::scoped_lock lock(m_Mutex);
			connections = m_Connections;
			for (const std::shared_ptr<Connection>& connection : m_Connections)
			{
				for (const RpcMessage& message : connection->Inbound)
				{
					for (const RpcItem& item : message.Items)
					{
						if (item.Request && item.Request->HasId)
							cancellations.emplace_back(connection, JsonRpc::MakeError(item.Request->Id, CommandError::Make(ErrorCode::Cancelled, "The editor is shutting down")));
					}
				}
				connection->Inbound.clear();
				connection->InboundRequests = 0;
			}
		}
		for (const auto& [connection, response] : cancellations)
			Send(connection, response);
		for (const std::shared_ptr<Connection>& connection : connections)
			CloseConnection(connection);
		for (const std::shared_ptr<Connection>& connection : connections)
		{
			if (connection->Writer.joinable())
				connection->Writer.join();
			// The writer shut the stream down; shut it down here too in case the writer never ran,
			// so a reader blocked in Receive() returns. The socket is released once both stopped.
			connection->Stream.Shutdown();
			if (connection->Reader.joinable())
				connection->Reader.join();
			connection->Stream.Close();
		}
		{
			std::scoped_lock lock(m_Mutex);
			m_Connections.clear();
		}
		m_Running = false;
		m_Port = 0;
	}

	void RpcServer::AcceptLoop()
	{
		while (!m_Stopping)
		{
			ReapFinished();
			Result<std::optional<TcpStream>> accepted = m_Listener.Accept(PollInterval);
			if (accepted.IsError())
			{
				MP_WARN("RPC server: {}", accepted.GetError());
				std::this_thread::sleep_for(PollInterval);
				continue;
			}
			if (!accepted->has_value())
				continue;

			auto connection = std::make_shared<Connection>();
			connection->Stream = std::move(**accepted);
			connection->Stream.SetMaxLineLength(m_Specification.MaxMessageBytes);
			bool refused = false;
			{
				std::scoped_lock lock(m_Mutex);
				size_t open = 0;
				for (const std::shared_ptr<Connection>& existing : m_Connections)
					open += existing->ReaderDone ? 0 : 1;
				refused = open >= m_Specification.MaxConnections;
				if (!refused)
				{
					connection->ID = m_NextConnectionID++;
					m_Connections.push_back(connection);
					m_LastActivity = std::chrono::steady_clock::now();
				}
			}
			if (refused)
			{
				// Outside the lock: the send may take up to a second.
				const Json refusal = JsonRpc::MakeError(nullptr, CommandError::Make(ErrorCode::Busy, fmt::format("The editor accepts at most {} connections", m_Specification.MaxConnections)).WithData("reason", "too many connections"));
				static_cast<void>(connection->Stream.SendLine(JsonUtils::Dump(refusal), std::chrono::seconds(1)));
				connection->Stream.Close();
				continue;
			}
			try
			{
				connection->Writer = std::thread([this, connection] { WriteLoop(connection); });
				connection->Reader = std::thread([this, connection] { ReadLoop(connection); });
			}
			catch (const std::system_error& error)
			{
				MP_ERROR("RPC server: cannot start the threads of a connection: {}", error.what());
				connection->ReaderDone = true;
				CloseConnection(connection);
			}
		}
	}

	void RpcServer::ReadLoop(const std::shared_ptr<Connection>& connection)
	{
		// Small messages until the client has authenticated: an unauthenticated client cannot make
		// the server buffer megabytes.
		LineFramer framer(std::min(m_Specification.MaxMessageBytes, m_Specification.MaxUnauthenticatedMessageBytes));
		bool framerRaised = false;
		const auto deadline = std::chrono::steady_clock::now() + m_Specification.AuthenticationTimeout;
		bool close = false;
		bool first = true;
		// std::function once, not a conversion per received chunk.
		const std::function<void(std::string_view)> onLine = [&](std::string_view line) {
			if (close)
				return;
			if (first && LooksLikeHttp(line))
			{
				close = true;
				return;
			}
			first = false;
			Touch();
			HandleLine(connection, line, close);
			if (connection->Authenticated && !framerRaised)
			{
				framer.SetMaxLineBytes(m_Specification.MaxMessageBytes);
				framerRaised = true;
			}
		};
		const std::function<void()> onOverflow = [&]() {
			first = false;
			const size_t limit = connection->Authenticated ? m_Specification.MaxMessageBytes : std::min(m_Specification.MaxMessageBytes, m_Specification.MaxUnauthenticatedMessageBytes);
			const std::string reason = fmt::format("message exceeds {} bytes", limit);
			Send(connection, JsonRpc::MakeError(nullptr, CommandError::Make(ErrorCode::InvalidRequest, fmt::format("Invalid request: {}", reason)).WithData("reason", reason)));
			if (!connection->Authenticated)
				close = true;
		};
		while (!m_Stopping && !close)
		{
			// Checked on every pass: a client trickling bytes must not stay unauthenticated forever.
			if (!connection->Authenticated && std::chrono::steady_clock::now() > deadline)
				break;
			Result<std::optional<std::string>> received = connection->Stream.Receive(PollInterval);
			if (received.IsError())
				break;
			if (!received->has_value())
				continue;
			framer.Append(**received, onLine, onOverflow);
		}
		CloseConnection(connection);
		connection->ReaderDone = true;
		Touch();
		Wake();
	}

	void RpcServer::WriteLoop(const std::shared_ptr<Connection>& connection)
	{
		for (;;)
		{
			std::string line;
			std::chrono::milliseconds timeout = SendTimeout;
			{
				std::unique_lock lock(connection->OutboundMutex);
				connection->OutboundSignal.wait(lock, [&] { return !connection->Outbound.empty() || connection->Closing; });
				if (connection->Outbound.empty())
					break;
				if (connection->Closing)
				{
					// Deliver what is queued, but never hold up shutdown for a client that reads slowly.
					const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(connection->ClosingDeadline - std::chrono::steady_clock::now());
					if (remaining <= std::chrono::milliseconds::zero())
					{
						connection->Outbound.clear();
						break;
					}
					timeout = std::min(timeout, remaining);
				}
				line = std::move(connection->Outbound.front());
				connection->Outbound.pop_front();
				connection->OutboundBytes -= std::min(connection->OutboundBytes, line.size());
			}
			if (connection->Stream.Send(line, timeout).IsError())
			{
				std::scoped_lock lock(connection->OutboundMutex);
				connection->BeginClosing();
				connection->Outbound.clear();
				break;
			}
		}
		// Shutdown, not Close: the reader may still be inside Receive(). The socket is released
		// after both threads have stopped (ReapFinished, Stop).
		connection->Stream.Shutdown();
		connection->WriterDone = true;
	}

	void RpcServer::HandleLine(const std::shared_ptr<Connection>& connection, std::string_view line, bool& closeAfter)
	{
		RpcMessage message = JsonRpc::Parse(line);
		const bool single = !message.IsBatch && message.Items.size() == 1;
		const RpcRequest* request = single && message.Items.front().Request ? &*message.Items.front().Request : nullptr;

		if (!connection->Authenticated)
		{
			if (!request || request->Method != "session.authenticate" || !request->HasId)
			{
				Send(connection, JsonRpc::MakeError(request ? request->Id : Json(nullptr), CommandError::Make(ErrorCode::Unauthorized, "Not authenticated: the first request must be session.authenticate with the token from Library/EditorSession.json")));
				closeAfter = true;
				return;
			}
			const std::optional<std::string> token = JsonUtils::GetString(request->Params, "token");
			if (!token || !SessionFile::TokensMatch(m_Specification.Token, *token))
			{
				Send(connection, JsonRpc::MakeError(request->Id, CommandError::Make(ErrorCode::Unauthorized, "Invalid session token")));
				closeAfter = true;
				return;
			}
			connection->Authenticated = true;
			Json result = m_Specification.AuthenticateResult.is_object() ? m_Specification.AuthenticateResult : Json::object();
			result["connectionId"] = fmt::format("c{}", connection->ID);
			Send(connection, JsonRpc::MakeResult(request->Id, std::move(result)));
			return;
		}

		if (single && !request)
		{
			// A malformed message: answered at once (nothing to execute).
			if (!message.Items.front().ErrorResponse.is_null())
				Send(connection, message.Items.front().ErrorResponse);
			return;
		}
		if (request && (request->Method == "session.ping" || request->Method == "session.authenticate"))
		{
			if (request->HasId)
				Send(connection, JsonRpc::MakeResult(request->Id, Json::object()));
			return;
		}

		if (message.IsBatch && message.Items.size() > m_Specification.MaxBatchRequests)
		{
			Send(connection, JsonRpc::MakeError(nullptr, CommandError::Make(ErrorCode::InvalidRequest, fmt::format("Invalid request: a batch holds at most {} requests, this one has {}", m_Specification.MaxBatchRequests, message.Items.size())).WithData("reason", "batch too large")));
			return;
		}

		std::vector<Json> refused;
		{
			std::scoped_lock lock(m_Mutex);
			if (connection->InboundRequests + message.Items.size() > m_Specification.MaxQueuedRequests && connection->InboundRequests > 0)
			{
				for (const RpcItem& item : message.Items)
				{
					if (item.Request && item.Request->HasId)
						refused.push_back(JsonRpc::MakeError(item.Request->Id, CommandError::Make(ErrorCode::Busy, "Too many queued requests on this connection").WithData("reason", "queue full")));
				}
			}
			else
			{
				connection->InboundRequests += message.Items.size();
				connection->Inbound.push_back(std::move(message));
				m_WorkSignal.notify_all();
			}
		}
		for (const Json& response : refused)
			Send(connection, response);
	}

	void RpcServer::Send(const std::shared_ptr<Connection>& connection, const Json& message)
	{
		std::string line = JsonUtils::Dump(message);
		line.push_back('\n');
		bool overflow = false;
		{
			std::scoped_lock lock(connection->OutboundMutex);
			if (connection->Closing)
				return;
			connection->OutboundBytes += line.size();
			overflow = connection->OutboundBytes > MaxOutboundBytes;
			if (overflow)
			{
				// The client does not read its responses: give up on it.
				connection->Outbound.clear();
				connection->BeginClosing();
			}
			else
				connection->Outbound.push_back(std::move(line));
		}
		if (overflow)
			MP_WARN("RPC connection c{} stopped reading; it was closed", connection->ID);
		connection->OutboundSignal.notify_one();
	}

	void RpcServer::CloseConnection(const std::shared_ptr<Connection>& connection)
	{
		{
			std::scoped_lock lock(connection->OutboundMutex);
			connection->BeginClosing();
		}
		connection->OutboundSignal.notify_one();
	}

	void RpcServer::ReapFinished()
	{
		std::vector<std::shared_ptr<Connection>> finished;
		{
			std::scoped_lock lock(m_Mutex);
			std::erase_if(m_Connections, [&](const std::shared_ptr<Connection>& connection) {
				// A closed connection's queued requests still run (a client may send editor.quit
				// and hang up); Pump() empties the queue, then the connection goes.
				if (!connection->ReaderDone || !connection->WriterDone || !connection->Inbound.empty())
					return false;
				finished.push_back(connection);
				return true;
			});
		}
		for (const std::shared_ptr<Connection>& connection : finished)
		{
			if (connection->Reader.joinable())
				connection->Reader.join();
			if (connection->Writer.joinable())
				connection->Writer.join();
			connection->Stream.Close();
		}
	}

	size_t RpcServer::Pump(const Dispatcher& dispatcher, std::chrono::milliseconds budget)
	{
		const auto start = std::chrono::steady_clock::now();
		size_t executed = 0;
		for (;;)
		{
			std::shared_ptr<Connection> connection;
			RpcMessage message;
			{
				std::scoped_lock lock(m_Mutex);
				const size_t count = m_Connections.size();
				for (size_t i = 0; i < count; i++)
				{
					const size_t index = (m_NextServed + i) % count;
					if (!m_Connections[index]->Inbound.empty())
					{
						connection = m_Connections[index];
						message = std::move(connection->Inbound.front());
						connection->Inbound.pop_front();
						connection->InboundRequests -= std::min(connection->InboundRequests, message.Items.size());
						m_NextServed = index + 1;
						break;
					}
				}
			}
			if (!connection)
				break;

			Json responses = Json::array();
			bool answeredEarly = false;
			for (RpcItem& item : message.Items)
			{
				if (!item.Request)
				{
					if (!item.ErrorResponse.is_null())
						responses.push_back(std::move(item.ErrorResponse));
					continue;
				}
				const RpcRequest& request = *item.Request;
				const bool single = !message.IsBatch && request.HasId;
				InFlight inFlight{ connection, request.Id, false };
				Ref<CommandAnswer> deferred;
				CommandResult result = [&] {
					// Listed while it runs (AnswerInFlight), whatever way the dispatcher leaves.
					const InFlightScope listed(m_InFlight, single ? &inFlight : nullptr);
					return request.Method.starts_with("session.")
						? CommandResult(CommandError::Make(ErrorCode::MethodNotFound, message.IsBatch ? fmt::format("'{}' cannot run inside a batch", request.Method) : fmt::format("Unknown session method '{}' (supported: session.authenticate, session.ping)", request.Method)))
						: dispatcher(request, single ? &deferred : nullptr);
				}();
				if (inFlight.Answered)
				{
					answeredEarly = true;
					continue;
				}
				if (deferred)
				{
					// Answered when the command completes (a debug.* wait), from the main thread.
					std::weak_ptr<Connection> target = connection;
					const Json id = request.Id;
					m_DeferredAnswers.push_back(deferred);
					deferred->SetCallback([this, target, id](const CommandResult& answer) {
						if (std::shared_ptr<Connection> open = target.lock())
							Send(open, answer.IsOk() ? JsonRpc::MakeResult(id, answer.GetValue()) : JsonRpc::MakeError(id, answer.GetError()));
					});
					continue;
				}
				if (!request.HasId)
				{
					if (!result.IsOk())
						MP_WARN("[rpc] notification {} failed: {}", request.Method, result.GetError().Message);
					continue;
				}
				responses.push_back(result.IsOk() ? JsonRpc::MakeResult(request.Id, std::move(result.GetValue())) : JsonRpc::MakeError(request.Id, result.GetError()));
			}
			if (message.IsBatch)
			{
				if (!responses.empty())
					Send(connection, responses);
			}
			else if (!responses.empty() && !answeredEarly)
				Send(connection, responses.front());
			std::erase_if(m_DeferredAnswers, [](const Ref<CommandAnswer>& answer) { return answer->IsComplete(); });

			executed++;
			if (std::chrono::steady_clock::now() - start >= budget)
				break;
		}
		return executed;
	}

	void RpcServer::AnswerInFlight(const CommandError& error)
	{
		for (InFlight* request : m_InFlight)
		{
			if (request->Answered)
				continue;
			request->Answered = true;
			if (std::shared_ptr<Connection> connection = request->Target.lock())
				Send(connection, JsonRpc::MakeError(request->Id, error));
		}
	}

	size_t RpcServer::GetDeferredCount() const
	{
		return static_cast<size_t>(std::count_if(m_DeferredAnswers.begin(), m_DeferredAnswers.end(), [](const Ref<CommandAnswer>& answer) { return !answer->IsComplete(); }));
	}

	void RpcServer::WaitForWork(std::chrono::milliseconds timeout)
	{
		std::unique_lock lock(m_Mutex);
		m_WorkSignal.wait_for(lock, timeout, [this] {
			if (m_WakeRequested)
				return true;
			for (const std::shared_ptr<Connection>& connection : m_Connections)
			{
				if (!connection->Inbound.empty())
					return true;
			}
			return false;
		});
		m_WakeRequested = false;
	}

	void RpcServer::Wake()
	{
		{
			std::scoped_lock lock(m_Mutex);
			m_WakeRequested = true;
		}
		m_WorkSignal.notify_all();
	}

	size_t RpcServer::GetConnectionCount() const
	{
		std::scoped_lock lock(m_Mutex);
		size_t open = 0;
		for (const std::shared_ptr<Connection>& connection : m_Connections)
			open += connection->ReaderDone ? 0 : 1;
		return open;
	}

	std::chrono::steady_clock::time_point RpcServer::GetLastActivity() const
	{
		std::scoped_lock lock(m_Mutex);
		return m_LastActivity;
	}

	void RpcServer::Touch()
	{
		std::scoped_lock lock(m_Mutex);
		m_LastActivity = std::chrono::steady_clock::now();
	}
}
