#include "mppch.h"
#include "DebugAdapterServer.h"

namespace Melaphyre {

	namespace {

		constexpr std::chrono::milliseconds AcceptPoll{ 200 };
		constexpr std::chrono::milliseconds ReceivePoll{ 200 };
		constexpr std::chrono::milliseconds SendTimeout{ 5000 };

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
		auto send = [connection](const std::string& json) {
			std::scoped_lock lock(connection->OutboundMutex);
			connection->Outbound.push_back(DebugAdapterFraming::Frame(json));
			connection->OutboundSignal.notify_all();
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
		if (!m_Connection)
		{
			std::optional<TcpStream> pending;
			{
				std::scoped_lock lock(m_Mutex);
				pending = std::move(m_Pending);
				m_Pending.reset();
			}
			if (pending)
				OpenConnection(std::move(*pending));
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
				CloseConnection();
				return;
			}
			if (!*message)
				break;
			// Handling a message may stop the game (a step finishing at once is not possible, but a
			// listener may run the host's loop): the adapter is checked again each time.
			m_Adapter->HandleMessage(**message);
		}
		if (!m_Adapter || m_Adapter->IsDisconnected() || m_Connection->Closed)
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
