#include "mppch.h"
#include "DebugAdapterServer.h"

namespace Melaphyre {

	namespace {

		constexpr std::chrono::milliseconds AcceptPoll{ 200 };
		constexpr std::chrono::milliseconds ReceivePoll{ 200 };
		constexpr std::chrono::milliseconds SendTimeout{ 5000 };
		// A client that stops reading (or a flood of output events) closes the connection past this much
		// unsent data; likewise for received data the main thread has not taken yet.
		constexpr size_t MaxQueuedBytes = 64ull * 1024 * 1024;

	}

	DebugAdapterServer::~DebugAdapterServer()
	{
		Stop();
	}

	Result<void> DebugAdapterServer::Start(const DebugAdapterServerSpecification& specification)
	{
		if (m_Running)
			return Error("the debug adapter server is already listening on port {}", m_Port);
		Result<TcpListener> listener = TcpListener::Listen(specification.Port);
		if (listener.IsError())
			return Error("the debug adapter server cannot listen on 127.0.0.1:{}: {}", specification.Port, listener.GetError());
		m_Specification = specification;
		m_Listener = std::move(*listener);
		m_Port = m_Listener.GetPort();
		m_Running = true;
		m_LastActivity = std::chrono::steady_clock::now();
		m_Acceptor = std::thread([this] { AcceptLoop(); });
		MP_CORE_INFO("Lua debug adapter listening on 127.0.0.1:{}", m_Port);
		return {};
	}

	void DebugAdapterServer::Stop()
	{
		if (!m_Running && !m_Connection)
			return;
		m_Running = false;
		if (m_Acceptor.joinable())
			m_Acceptor.join();
		CloseConnection();
		m_Listener.Close();
		std::scoped_lock lock(m_Mutex);
		if (m_Pending)
		{
			m_Pending->Shutdown();
			m_Pending->Close();
			m_Pending.reset();
		}
	}

	void DebugAdapterServer::SetProjectDirectory(const std::filesystem::path& directory)
	{
		m_Specification.Adapter.ProjectDirectory = directory;
		if (m_Adapter)
			m_Adapter->SetProjectDirectory(directory);
	}

	void DebugAdapterServer::AcceptLoop()
	{
		while (m_Running)
		{
			Result<std::optional<TcpStream>> accepted = m_Listener.Accept(AcceptPoll);
			if (accepted.IsError() || !*accepted)
				continue;
			std::scoped_lock lock(m_Mutex);
			if (m_HasClient || m_Pending)
			{
				// One client at a time: a second debugger is turned away.
				(*accepted)->Shutdown();
				(*accepted)->Close();
				continue;
			}
			m_Pending = std::move(**accepted);
			m_WorkSignal.notify_all();
		}
	}

	void DebugAdapterServer::ReadLoop(Connection& connection)
	{
		while (!connection.Closed)
		{
			Result<std::optional<std::string>> received = connection.Stream.Receive(ReceivePoll);
			if (received.IsError())
			{
				connection.Closed = true;
				std::scoped_lock lock(m_Mutex);
				m_WorkSignal.notify_all();
				return;
			}
			if (!*received || (*received)->empty())
				continue;
			std::scoped_lock lock(m_Mutex);
			if (m_Received.size() + (*received)->size() > MaxQueuedBytes)
			{
				connection.Closed = true;
				m_WorkSignal.notify_all();
				return;
			}
			m_Received += **received;
			m_WorkSignal.notify_all();
		}
	}

	void DebugAdapterServer::WriteLoop(Connection& connection)
	{
		for (;;)
		{
			std::string message;
			{
				std::unique_lock lock(connection.OutboundMutex);
				connection.OutboundSignal.wait(lock, [&] { return !connection.Outbound.empty() || connection.Closing || connection.Closed; });
				if (connection.Outbound.empty() || connection.Closed)
					return;
				message = std::move(connection.Outbound.front());
				connection.Outbound.pop_front();
				connection.OutboundBytes -= message.size();
			}
			if (connection.Stream.Send(message, SendTimeout).IsError())
			{
				connection.Closed = true;
				std::scoped_lock lock(m_Mutex);
				m_WorkSignal.notify_all();
				return;
			}
		}
	}

	void DebugAdapterServer::OpenConnection(TcpStream stream)
	{
		m_Connection = std::make_unique<Connection>();
		m_Connection->Stream = std::move(stream);
		Connection* connection = m_Connection.get();
		m_HasClient = true;
		m_Framing = DebugAdapterFraming();
		connection->Reader = std::thread([this, connection] { ReadLoop(*connection); });
		connection->Writer = std::thread([this, connection] { WriteLoop(*connection); });
		auto send = [this, connection](const std::string& json) {
			std::string framed = DebugAdapterFraming::Frame(json);
			{
				std::scoped_lock lock(connection->OutboundMutex);
				if (connection->OutboundBytes + framed.size() <= MaxQueuedBytes)
				{
					connection->OutboundBytes += framed.size();
					connection->Outbound.push_back(std::move(framed));
					connection->OutboundSignal.notify_all();
					return;
				}
				connection->Closed = true;
				connection->OutboundSignal.notify_all();
			}
			std::scoped_lock lock(m_Mutex);
			m_WorkSignal.notify_all();
		};
		m_Adapter = std::make_unique<DebugAdapter>(m_Specification.Adapter, send, m_Host);
		MP_CORE_INFO("Lua debugger client connected");
	}

	void DebugAdapterServer::CloseConnection()
	{
		// The session ends first (a stopped game continues), while the client may still hear it.
		m_Adapter.reset();
		if (!m_Connection)
			return;
		Connection& connection = *m_Connection;
		{
			std::scoped_lock lock(connection.OutboundMutex);
			connection.Closing = true;
			connection.OutboundSignal.notify_all();
		}
		if (connection.Writer.joinable())
			connection.Writer.join();
		connection.Closed = true;
		connection.Stream.Shutdown();
		if (connection.Reader.joinable())
			connection.Reader.join();
		connection.Stream.Close();
		m_Connection.reset();
		{
			std::scoped_lock lock(m_Mutex);
			m_Received.clear();
		}
		m_HasClient = false;
		MP_CORE_INFO("Lua debugger client disconnected");
	}

	void DebugAdapterServer::Pump()
	{
		// Pump may nest (a message's handling stops the game, and the stop loop pumps again): connections
		// open and close only in the outermost one, so the adapter of a message being handled lives on.
		struct Depth
		{
			uint32_t& Value;
			explicit Depth(uint32_t& value)
				: Value(value)
			{
				Value++;
			}
			~Depth() { Value--; }
			Depth(const Depth&) = delete;
			Depth& operator=(const Depth&) = delete;
		} depth(m_PumpDepth);
		const bool outermost = m_PumpDepth == 1;

		if (!m_Connection && outermost)
		{
			std::optional<TcpStream> pending;
			{
				std::scoped_lock lock(m_Mutex);
				pending = std::move(m_Pending);
				m_Pending.reset();
				// Taken under the lock, so the acceptor turns a second client away from now on.
				if (pending)
					m_HasClient = true;
			}
			if (pending)
			{
				m_LastActivity = std::chrono::steady_clock::now();
				OpenConnection(std::move(*pending));
			}
		}
		if (!m_Connection)
			return;

		std::string received;
		{
			std::scoped_lock lock(m_Mutex);
			received.swap(m_Received);
			m_WakeRequested = false;
		}
		m_Framing.Append(received);
		while (m_Adapter && !m_Adapter->IsDisconnected())
		{
			Result<std::optional<std::string>> message = m_Framing.Next();
			if (message.IsError())
			{
				MP_CORE_WARN("Lua debugger client sent a malformed message ({}); closing the connection", message.GetError());
				m_Adapter->Disconnect();
				break;
			}
			if (!*message)
				break;
			m_LastActivity = std::chrono::steady_clock::now();
			// Handling a message may stop the game (a step finishing at once is not possible, but a
			// listener may run the host's loop): the adapter is checked again each time.
			m_Adapter->HandleMessage(**message);
		}
		if (outermost && (!m_Adapter || m_Adapter->IsDisconnected() || m_Connection->Closed))
			CloseConnection();
	}

	void DebugAdapterServer::WaitForWork(std::chrono::milliseconds timeout)
	{
		std::unique_lock lock(m_Mutex);
		m_WorkSignal.wait_for(lock, timeout, [this] { return m_WakeRequested || m_Pending.has_value() || !m_Received.empty() || (m_Connection && m_Connection->Closed); });
		m_WakeRequested = false;
	}

	void DebugAdapterServer::Wake()
	{
		std::scoped_lock lock(m_Mutex);
		m_WakeRequested = true;
		m_WorkSignal.notify_all();
	}

	void DebugAdapterServer::NotifyTerminated(std::optional<int> exitCode)
	{
		if (m_Adapter)
			m_Adapter->SendTerminated(exitCode);
	}

}
