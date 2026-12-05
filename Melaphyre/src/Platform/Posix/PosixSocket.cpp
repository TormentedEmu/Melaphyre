#include "mppch.h"
#include "Melaphyre/Core/Platform.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace Melaphyre {

	namespace {

		int ToFd(TcpStream::NativeHandle handle)
		{
			return static_cast<int>(handle);
		}

		// Writing to a socket whose peer has gone must report an error instead of raising SIGPIPE.
#if defined(MSG_NOSIGNAL)
		constexpr int SendFlags = MSG_NOSIGNAL;
#else
		constexpr int SendFlags = 0;
#endif

		Result<int> CreateSocket()
		{
#if defined(__linux__)
			const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
			if (fd < 0)
				return Error("Cannot create a socket: {}", std::strerror(errno));
#else
			const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			if (fd < 0)
				return Error("Cannot create a socket: {}", std::strerror(errno));
			fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
			if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) != 0)
			{
				const int error = errno;
				close(fd);
				return Error("Cannot make a socket non-blocking: {}", std::strerror(error));
			}
#if defined(SO_NOSIGPIPE)
			int noSigPipe = 1;
			setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe));
#endif
			return fd;
		}

		void ConfigureStreamSocket(int fd)
		{
			int noDelay = 1;
			setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));
		}

		Result<bool> WaitForSocket(int fd, bool write, std::chrono::milliseconds timeout)
		{
			pollfd descriptor = {};
			descriptor.fd = fd;
			descriptor.events = write ? POLLOUT : POLLIN;
			const int milliseconds = static_cast<int>(std::clamp<int64_t>(timeout.count(), 0, INT32_MAX));
			for (;;)
			{
				const int ready = poll(&descriptor, 1, milliseconds);
				if (ready >= 0)
					return ready > 0;
				if (errno != EINTR)
					return Error("Waiting on a socket failed: {}", std::strerror(errno));
			}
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
		Result<int> created = CreateSocket();
		if (created.IsError())
			return Error(created.GetError());
		const int fd = *created;
		TcpStream stream(static_cast<NativeHandle>(fd));
		ConfigureStreamSocket(fd);

		const sockaddr_in address = LoopbackAddress(port);
		if (connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
		{
			if (errno != EINPROGRESS)
				return Error("Cannot connect to 127.0.0.1:{}: {}", port, std::strerror(errno));

			Result<bool> writable = WaitForSocket(fd, true, timeout);
			if (writable.IsError())
				return Error(writable.GetError());
			if (!*writable)
				return Error("Connecting to 127.0.0.1:{} timed out", port);

			int socketError = 0;
			socklen_t length = sizeof(socketError);
			getsockopt(fd, SOL_SOCKET, SO_ERROR, &socketError, &length);
			if (socketError != 0)
				return Error("Cannot connect to 127.0.0.1:{}: {}", port, std::strerror(socketError));
		}
		return stream;
	}

	void TcpStream::Shutdown()
	{
		if (m_Shutdown.exchange(true))
			return;
		const NativeHandle socket = m_Socket.load();
		if (socket != InvalidHandle)
			shutdown(ToFd(socket), SHUT_RDWR);
	}

	void TcpStream::Close()
	{
		const NativeHandle socket = m_Socket.exchange(InvalidHandle);
		m_Shutdown = false;
		if (socket != InvalidHandle)
			close(ToFd(socket));
	}

	Result<void> TcpStream::Send(std::string_view data, std::chrono::milliseconds timeout)
	{
		if (!IsOpen())
			return Error("TcpStream::Send: the stream is closed");

		const auto deadline = std::chrono::steady_clock::now() + Platform::ClampTimeout(timeout);
		while (!data.empty())
		{
			const ssize_t sent = send(ToFd(m_Socket), data.data(), data.size(), SendFlags);
			if (sent > 0)
			{
				data.remove_prefix(static_cast<size_t>(sent));
				continue;
			}
			if (sent < 0 && errno == EINTR)
				continue;
			if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
			{
				const int error = errno;
				Shutdown();
				return Error("TcpStream::Send failed: {}", std::strerror(error));
			}

			const auto now = std::chrono::steady_clock::now();
			if (now >= deadline)
			{
				Shutdown();
				return Error("TcpStream::Send timed out");
			}
			Result<bool> writable = WaitForSocket(ToFd(m_Socket), true, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now));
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

		Result<bool> readable = WaitForSocket(ToFd(m_Socket), false, timeout);
		if (readable.IsError())
		{
			Shutdown();
			return Error(readable.GetError());
		}
		if (!*readable)
			return std::optional<std::string>();

		char buffer[16 * 1024];
		for (;;)
		{
			const ssize_t received = recv(ToFd(m_Socket), buffer, sizeof(buffer), 0);
			if (received > 0)
				return std::optional<std::string>(std::string(buffer, static_cast<size_t>(received)));
			if (received == 0)
			{
				Shutdown();
				return Error("TcpStream::Receive: the connection was closed by the peer");
			}
			if (errno == EINTR)
				continue;
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				return std::optional<std::string>();

			const int error = errno;
			Shutdown();
			return Error("TcpStream::Receive failed: {}", std::strerror(error));
		}
	}

	Result<TcpListener> TcpListener::Listen(uint16_t port)
	{
		Result<int> created = CreateSocket();
		if (created.IsError())
			return Error(created.GetError());
		const int fd = *created;

		TcpListener listener;
		listener.m_Socket = static_cast<TcpStream::NativeHandle>(fd);

		// Allows restarting a server on the same port while old connections are in TIME_WAIT.
		int reuse = 1;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

		const sockaddr_in address = LoopbackAddress(port);
		if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
			return Error("Cannot listen on 127.0.0.1:{}: {}", port, std::strerror(errno));
		if (listen(fd, SOMAXCONN) != 0)
			return Error("Cannot listen on 127.0.0.1:{}: {}", port, std::strerror(errno));

		sockaddr_in bound = {};
		socklen_t length = sizeof(bound);
		if (getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &length) != 0)
			return Error("Cannot query the listening port: {}", std::strerror(errno));
		listener.m_Port = ntohs(bound.sin_port);
		return listener;
	}

	Result<std::optional<TcpStream>> TcpListener::Accept(std::chrono::milliseconds timeout)
	{
		if (!IsOpen())
			return Error("TcpListener::Accept: the listener is closed");

		Result<bool> readable = WaitForSocket(ToFd(m_Socket), false, timeout);
		if (readable.IsError())
			return Error(readable.GetError());
		if (!*readable)
			return std::optional<TcpStream>();

#if defined(__linux__)
		const int client = accept4(ToFd(m_Socket), nullptr, nullptr, SOCK_CLOEXEC);
#else
		const int client = accept(ToFd(m_Socket), nullptr, nullptr);
#endif
		if (client < 0)
		{
			if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNABORTED || errno == EINTR)
				return std::optional<TcpStream>();
			return Error("TcpListener::Accept failed: {}", std::strerror(errno));
		}

		TcpStream stream(static_cast<TcpStream::NativeHandle>(client));
		fcntl(client, F_SETFD, FD_CLOEXEC);
		if (fcntl(client, F_SETFL, fcntl(client, F_GETFL, 0) | O_NONBLOCK) != 0)
			return Error("Cannot make a socket non-blocking: {}", std::strerror(errno));
#if defined(SO_NOSIGPIPE)
		int noSigPipe = 1;
		setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe));
#endif
		ConfigureStreamSocket(client);
		return std::optional<TcpStream>(std::move(stream));
	}

	void TcpListener::Close()
	{
		if (m_Socket != TcpStream::InvalidHandle)
		{
			close(ToFd(m_Socket));
			m_Socket = TcpStream::InvalidHandle;
			m_Port = 0;
		}
	}

}
