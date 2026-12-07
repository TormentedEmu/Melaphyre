#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Scripting/Debug/DebugAdapter.h"
#include "Melaphyre/Scripting/Debug/DebugAdapterFraming.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace Melaphyre {

	struct DebugAdapterServerSpecification
	{
		uint16_t Port = 0; // 0: an ephemeral port (tests)
		DebugAdapterOptions Adapter;
	};

	// The Lua debugger's Debug Adapter Protocol server (Docs/Design/LuaDebugger.md §8): TCP on 127.0.0.1
	// only, one client at a time (others are closed at once), framed with Content-Length headers. Bytes
	// move on a reader and a writer thread; every message is handled on the main thread by Pump(), which
	// the host calls every frame and from its stop loop. Off unless a host starts it: evaluate runs any
	// Lua in the game, so it is for the developer's own machine.
	class DebugAdapterServer
	{
	public:
		DebugAdapterServer() = default;
		~DebugAdapterServer();

		DebugAdapterServer(const DebugAdapterServer&) = delete;
		DebugAdapterServer& operator=(const DebugAdapterServer&) = delete;

		Result<void> Start(const DebugAdapterServerSpecification& specification);
		// Closes the client's connection (its debugger session ends) and stops listening.
		void Stop();
		bool IsRunning() const { return m_Running; }
		uint16_t GetPort() const { return m_Port; }
		void SetHost(IDebugAdapterHost* host) { m_Host = host; }
		// For the client connected now and later ones (DebugAdapterOptions::ProjectDirectory).
		void SetProjectDirectory(const std::filesystem::path& directory);
		const std::filesystem::path& GetProjectDirectory() const { return m_Specification.Adapter.ProjectDirectory; }

		// Main thread: takes a new connection, handles what arrived, closes a finished connection.
		void Pump();
		// Blocks until a connection or bytes arrive, Wake() is called, or `timeout` passes.
		void WaitForWork(std::chrono::milliseconds timeout);
		void Wake();

		bool HasClient() const { return m_Adapter != nullptr; }
		// The last connection or message handled (main thread); the server's start before any.
		std::chrono::steady_clock::time_point GetLastActivity() const { return m_LastActivity; }
		// The client sent configurationDone (its breakpoints are set): --lua-debug-wait starts the game.
		bool IsClientConfigured() const { return m_Adapter && m_Adapter->IsConfigured(); }
		// The debuggee ends: the client hears "terminated" (and "exited" with the code).
		void NotifyTerminated(std::optional<int> exitCode);
	private:
		struct Connection
		{
			TcpStream Stream;
			std::thread Reader;
			std::thread Writer;
			std::atomic<bool> Closed = false;  // the peer is gone (or sending failed)
			std::atomic<bool> Closing = false; // the writer sends what is queued, then ends
			std::mutex OutboundMutex;
			std::condition_variable OutboundSignal;
			std::deque<std::string> Outbound;
			size_t OutboundBytes = 0; // guarded by OutboundMutex
		};

		void AcceptLoop();
		void ReadLoop(Connection& connection);
		void WriteLoop(Connection& connection);
		void OpenConnection(TcpStream stream);
		void CloseConnection();
	private:
		DebugAdapterServerSpecification m_Specification;
		IDebugAdapterHost* m_Host = nullptr;
		TcpListener m_Listener;
		uint16_t m_Port = 0;
		std::atomic<bool> m_Running = false;
		std::thread m_Acceptor;

		std::mutex m_Mutex; // guards the pending connection, the received bytes and the wake flag
		std::condition_variable m_WorkSignal;
		std::optional<TcpStream> m_Pending;
		std::atomic<bool> m_HasClient = false;
		std::string m_Received;
		bool m_WakeRequested = false;

		std::unique_ptr<Connection> m_Connection;
		std::unique_ptr<DebugAdapter> m_Adapter;
		DebugAdapterFraming m_Framing;
		uint32_t m_PumpDepth = 0;
		std::chrono::steady_clock::time_point m_LastActivity = std::chrono::steady_clock::now();
	};

}
