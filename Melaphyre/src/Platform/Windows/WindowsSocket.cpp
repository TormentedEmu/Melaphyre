#include "mppch.h"
#include "Melaphyre/Core/Platform.h"

#include "Platform/Windows/WindowsUtils.h"

#include <WinSock2.h>
#include <WS2tcpip.h>

#include <mutex>

namespace Melaphyre {

	namespace {

		std::string FormatSocketError(int error)
		{
			return Windows::FormatError(static_cast<DWORD>(error));
		}

		// Winsock is initialized once per process and stays initialized until the process exits.
		Result<void> EnsureWinsock()
		{
			static std::once_flag s_Once;
			static int s_StartupError = 0;
			std::call_once(s_Once, [] {
				WSADATA data = {};
				s_StartupError = WSAStartup(MAKEWORD(2, 2), &data);
			});
			if (s_StartupError != 0)
				return Error("Cannot initialize Winsock: {}", FormatSocketError(s_StartupError));
			return {};
		}

		SOCKET ToSocket(TcpStream::NativeHandle handle)
		{
			return static_cast<SOCKET>(handle);
		}

		Result<void> ConfigureStreamSocket(SOCKET socket)
		{
			u_long nonBlocking = 1;
			if (ioctlsocket(socket, FIONBIO, &nonBlocking) != 0)
				return Error("Cannot make a socket non-blocking: {}", FormatSocketError(WSAGetLastError()));

			BOOL noDelay = TRUE;
			if (setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay)) != 0)
				return Error("Cannot configure a socket: {}", FormatSocketError(WSAGetLastError()));
			return {};
		}

		// Waits until the socket is readable (or writable). Returns false on timeout.
		Result<bool> WaitForSocket(SOCKET socket, bool write, std::chrono::milliseconds timeout)
		{
			WSAPOLLFD descriptor = {};
			descriptor.fd = socket;
			descriptor.events = write ? POLLWRNORM : POLLRDNORM;
			const int milliseconds = static_cast<int>(std::clamp<int64_t>(timeout.count(), 0, INT32_MAX));
			const int ready = WSAPoll(&descriptor, 1, milliseconds);
			if (ready == SOCKET_ERROR)
				return Error("Waiting on a socket failed: {}", FormatSocketError(WSAGetLastError()));
			return ready > 0;
		}

		sockaddr_in LoopbackAddress(uint16_t port)
		{
			sockaddr_in address = {};
			address.sin_family = AF_INET;
			address.sin_port = htons(port);
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			return address;
		}

	}

	Result<TcpStream> TcpStream::Connect(uint16_t port, std::chrono::milliseconds timeout)
	{
		if (Result<void> startup = EnsureWinsock(); startup.IsError())
			return Error(startup.GetError());

		SOCKET socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
		if (socket == INVALID_SOCKET)
			return Error("Cannot create a socket: {}", FormatSocketError(WSAGetLastError()));
		TcpStream stream(static_cast<NativeHandle>(socket));

		if (Result<void> configured = ConfigureStreamSocket(socket); configured.IsError())
			return Error(configured.GetError());

		const sockaddr_in address = LoopbackAddress(port);
		if (connect(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
		{
			const int error = WSAGetLastError();
			if (error != WSAEWOULDBLOCK)
				return Error("Cannot connect to 127.0.0.1:{}: {}", port, FormatSocketError(error));

			Result<bool> writable = WaitForSocket(socket, true, timeout);
			if (writable.IsError())
				return Error(writable.GetError());
			if (!*writable)
				return Error("Connecting to 127.0.0.1:{} timed out", port);

			int socketError = 0;
			int length = sizeof(socketError);
			getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socketError), &length);
			if (socketError != 0)
				return Error("Cannot connect to 127.0.0.1:{}: {}", port, FormatSocketError(socketError));
		}
		return stream;
	}

	void TcpStream::Shutdown()
	{
		if (m_Shutdown.exchange(true))
			return;
		const NativeHandle socket = m_Socket.load();
		if (socket != InvalidHandle)
			shutdown(ToSocket(socket), SD_BOTH);
	}

	void TcpStream::Close()
	{
		const NativeHandle socket = m_Socket.exchange(InvalidHandle);
		m_Shutdown = false;
		if (socket != InvalidHandle)
			closesocket(ToSocket(socket));
	}

	Result<void> TcpStream::Send(std::string_view data, std::chrono::milliseconds timeout)
	{
		if (!IsOpen())
			return Error("TcpStream::Send: the stream is closed");

		const auto deadline = std::chrono::steady_clock::now() + Platform::ClampTimeout(timeout);
		while (!data.empty())
		{
			const int chunk = static_cast<int>(std::min<size_t>(data.size(), 1 << 20));
			const int sent = send(ToSocket(m_Socket), data.data(), chunk, 0);
			if (sent > 0)
			{
				data.remove_prefix(static_cast<size_t>(sent));
				continue;
			}

			const int error = WSAGetLastError();
			if (error != WSAEWOULDBLOCK)
			{
				Shutdown();
				return Error("TcpStream::Send failed: {}", FormatSocketError(error));
			}

			const auto now = std::chrono::steady_clock::now();
			if (now >= deadline)
			{
				Shutdown();
				return Error("TcpStream::Send timed out");
			}
			Result<bool> writable = WaitForSocket(ToSocket(m_Socket), true, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now));
			if (writable.IsError())
			{
				Shutdown();
				return Error(writable.GetError());
			}
		}
		return {};
	}

	Result<std::optional<std::string>> TcpStream::ReceiveAvailable(std::chrono::milliseconds timeout)
	{
		if (!IsOpen())
			return Error("TcpStream::Receive: the stream is closed");

		Result<bool> readable = WaitForSocket(ToSocket(m_Socket), false, timeout);
		if (readable.IsError())
		{
			Shutdown();
			return Error(readable.GetError());
		}
		if (!*readable)
			return std::optional<std::string>();

		char buffer[16 * 1024];
		const int received = recv(ToSocket(m_Socket), buffer, sizeof(buffer), 0);
		if (received > 0)
			return std::optional<std::string>(std::string(buffer, static_cast<size_t>(received)));
		if (received == 0)
		{
			Shutdown();
			return Error("TcpStream::Receive: the connection was closed by the peer");
		}

		const int error = WSAGetLastError();
		if (error == WSAEWOULDBLOCK)
			return std::optional<std::string>();
		Shutdown();
		return Error("TcpStream::Receive failed: {}", FormatSocketError(error));
	}

	Result<TcpListener> TcpListener::Listen(uint16_t port)
	{
		if (Result<void> startup = EnsureWinsock(); startup.IsError())
			return Error(startup.GetError());

		SOCKET socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
		if (socket == INVALID_SOCKET)
			return Error("Cannot create a socket: {}", FormatSocketError(WSAGetLastError()));

		TcpListener listener;
		listener.m_Socket = static_cast<TcpStream::NativeHandle>(socket);

		// No other process may bind the same port while we listen on it.
		BOOL exclusive = TRUE;
		setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));

		u_long nonBlocking = 1;
		if (ioctlsocket(socket, FIONBIO, &nonBlocking) != 0)
			return Error("Cannot make a socket non-blocking: {}", FormatSocketError(WSAGetLastError()));

		const sockaddr_in address = LoopbackAddress(port);
		if (bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
			return Error("Cannot listen on 127.0.0.1:{}: {}", port, FormatSocketError(WSAGetLastError()));
		if (listen(socket, SOMAXCONN) != 0)
			return Error("Cannot listen on 127.0.0.1:{}: {}", port, FormatSocketError(WSAGetLastError()));

		sockaddr_in bound = {};
		int length = sizeof(bound);
		if (getsockname(socket, reinterpret_cast<sockaddr*>(&bound), &length) != 0)
			return Error("Cannot query the listening port: {}", FormatSocketError(WSAGetLastError()));
		listener.m_Port = ntohs(bound.sin_port);
		return listener;
	}

	Result<std::optional<TcpStream>> TcpListener::Accept(std::chrono::milliseconds timeout)
	{
		if (!IsOpen())
			return Error("TcpListener::Accept: the listener is closed");

		Result<bool> readable = WaitForSocket(ToSocket(m_Socket), false, timeout);
		if (readable.IsError())
			return Error(readable.GetError());
		if (!*readable)
			return std::optional<TcpStream>();

		SOCKET client = accept(ToSocket(m_Socket), nullptr, nullptr);
		if (client == INVALID_SOCKET)
		{
			const int error = WSAGetLastError();
			if (error == WSAEWOULDBLOCK || error == WSAECONNRESET)
				return std::optional<TcpStream>();
			return Error("TcpListener::Accept failed: {}", FormatSocketError(error));
		}

		TcpStream stream(static_cast<TcpStream::NativeHandle>(client));
		SetHandleInformation(reinterpret_cast<HANDLE>(client), HANDLE_FLAG_INHERIT, 0);
		if (Result<void> configured = ConfigureStreamSocket(client); configured.IsError())
			return Error(configured.GetError());
		return std::optional<TcpStream>(std::move(stream));
	}

	void TcpListener::Close()
	{
		if (m_Socket != TcpStream::InvalidHandle)
		{
			closesocket(ToSocket(m_Socket));
			m_Socket = TcpStream::InvalidHandle;
			m_Port = 0;
		}
	}

}
