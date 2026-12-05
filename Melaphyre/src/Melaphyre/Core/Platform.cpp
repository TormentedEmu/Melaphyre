#include "mppch.h"
#include "Platform.h"

// The operating-system independent parts of the platform services. The rest lives in
// src/Platform/Windows and src/Platform/Posix.

namespace Melaphyre {

	double Platform::GetTime()
	{
		return static_cast<double>(GetTimeNanoseconds()) * 1e-9;
	}

	TcpStream::TcpStream(NativeHandle socket)
		: m_Socket(socket)
	{
	}

	TcpStream::TcpStream(TcpStream&& other) noexcept
		: m_Socket(other.m_Socket.exchange(InvalidHandle)), m_Shutdown(other.m_Shutdown.exchange(false)), m_ReceiveBuffer(std::move(other.m_ReceiveBuffer)), m_ScannedLength(std::exchange(other.m_ScannedLength, size_t(0))), m_MaxLineLength(other.m_MaxLineLength)
	{
	}

	TcpStream& TcpStream::operator=(TcpStream&& other) noexcept
	{
		if (this != &other)
		{
			Close();
			m_Socket = other.m_Socket.exchange(InvalidHandle);
			m_Shutdown = other.m_Shutdown.exchange(false);
			m_ReceiveBuffer = std::move(other.m_ReceiveBuffer);
			m_ScannedLength = std::exchange(other.m_ScannedLength, size_t(0));
			m_MaxLineLength = other.m_MaxLineLength;
		}
		return *this;
	}

	TcpStream::~TcpStream()
	{
		Close();
	}

	Result<std::optional<std::string>> TcpStream::Receive(std::chrono::milliseconds timeout)
	{
		// Data that ReceiveLine() buffered but did not return yet comes first.
		if (!m_ReceiveBuffer.empty())
		{
			m_ScannedLength = 0;
			return std::optional<std::string>(std::exchange(m_ReceiveBuffer, std::string()));
		}
		return ReceiveAvailable(timeout);
	}

	Result<void> TcpStream::SendLine(std::string_view line, std::chrono::milliseconds timeout)
	{
		if (line.find('\n') != std::string_view::npos)
			return Error("TcpStream::SendLine: the line contains a newline character");

		std::string message;
		message.reserve(line.size() + 1);
		message.append(line);
		message.push_back('\n');
		return Send(message, timeout);
	}

	Result<std::optional<std::string>> TcpStream::ReceiveLine(std::chrono::milliseconds timeout)
	{
		if (std::optional<std::string> line = ExtractLine())
			return line;
		if (!IsOpen())
			return Error("TcpStream::ReceiveLine: the stream is closed");

		const auto deadline = std::chrono::steady_clock::now() + Platform::ClampTimeout(timeout);
		for (;;)
		{
			const auto now = std::chrono::steady_clock::now();
			const auto remaining = now < deadline ? std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now) : std::chrono::milliseconds(0);

			Result<std::optional<std::string>> received = ReceiveAvailable(remaining);
			if (received.IsError())
				return received;
			if (!received->has_value())
				return std::optional<std::string>();

			m_ReceiveBuffer.append(**received);
			if (std::optional<std::string> line = ExtractLine())
				return line;

			if (m_ReceiveBuffer.size() > m_MaxLineLength)
			{
				Shutdown();
				m_ReceiveBuffer.clear();
				m_ScannedLength = 0;
				return Error("TcpStream::ReceiveLine: a line exceeds the maximum length of {} bytes", m_MaxLineLength);
			}
			if (remaining.count() == 0)
				return std::optional<std::string>();
		}
	}

	std::optional<std::string> TcpStream::ExtractLine()
	{
		// Only the bytes received since the last search are scanned, so long lines stay linear.
		const size_t newline = m_ReceiveBuffer.find('\n', m_ScannedLength);
		if (newline == std::string::npos)
		{
			m_ScannedLength = m_ReceiveBuffer.size();
			return std::nullopt;
		}
		m_ScannedLength = 0;

		size_t length = newline;
		if (length > 0 && m_ReceiveBuffer[length - 1] == '\r')
			--length;

		std::string line = m_ReceiveBuffer.substr(0, length);
		m_ReceiveBuffer.erase(0, newline + 1);
		return line;
	}

	TcpListener::TcpListener(TcpListener&& other) noexcept
		: m_Socket(std::exchange(other.m_Socket, TcpStream::InvalidHandle)), m_Port(std::exchange(other.m_Port, uint16_t(0)))
	{
	}

	TcpListener& TcpListener::operator=(TcpListener&& other) noexcept
	{
		if (this != &other)
		{
			Close();
			m_Socket = std::exchange(other.m_Socket, TcpStream::InvalidHandle);
			m_Port = std::exchange(other.m_Port, uint16_t(0));
		}
		return *this;
	}

	TcpListener::~TcpListener()
	{
		Close();
	}

	FileLock::FileLock(FileLock&& other) noexcept
		: m_Handle(std::exchange(other.m_Handle, InvalidHandle))
	{
	}

	FileLock& FileLock::operator=(FileLock&& other) noexcept
	{
		if (this != &other)
		{
			Release();
			m_Handle = std::exchange(other.m_Handle, InvalidHandle);
		}
		return *this;
	}

	FileLock::~FileLock()
	{
		Release();
	}

	Result<ProcessResult> Process::Run(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory, std::optional<std::chrono::milliseconds> timeout)
	{
		ProcessRunOptions options;
		options.WorkingDirectory = workingDirectory;
		options.Timeout = timeout;
		return Run(executable, arguments, options);
	}

	Result<ProcessID> Process::Spawn(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory)
	{
		ProcessSpawnOptions options;
		options.WorkingDirectory = workingDirectory;
		return Spawn(executable, arguments, options);
	}

}
