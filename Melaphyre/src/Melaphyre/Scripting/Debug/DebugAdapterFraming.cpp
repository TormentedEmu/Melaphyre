#include "mppch.h"
#include "DebugAdapterFraming.h"

#include <cctype>
#include <charconv>

namespace Melaphyre {

	namespace {

		bool EqualsIgnoringCase(std::string_view a, std::string_view b)
		{
			if (a.size() != b.size())
				return false;
			for (size_t i = 0; i < a.size(); i++)
			{
				if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
					return false;
			}
			return true;
		}

	}

	Result<std::optional<std::string>> DebugAdapterFraming::Next()
	{
		const size_t headerEnd = m_Buffer.find("\r\n\r\n");
		if (headerEnd == std::string::npos)
		{
			if (m_Buffer.size() > MaxHeaderBytes)
				return Error("the message header is longer than {} bytes", MaxHeaderBytes);
			return std::optional<std::string>();
		}
		if (headerEnd > MaxHeaderBytes)
			return Error("the message header is longer than {} bytes", MaxHeaderBytes);

		std::optional<size_t> length;
		size_t lineStart = 0;
		while (lineStart < headerEnd)
		{
			size_t lineEnd = m_Buffer.find("\r\n", lineStart);
			if (lineEnd == std::string::npos || lineEnd > headerEnd)
				lineEnd = headerEnd;
			const std::string_view line = std::string_view(m_Buffer).substr(lineStart, lineEnd - lineStart);
			const size_t colon = line.find(':');
			if (colon == std::string_view::npos)
				return Error("malformed header line '{}'", line);
			std::string_view name = line.substr(0, colon);
			std::string_view value = line.substr(colon + 1);
			while (!value.empty() && value.front() == ' ')
				value.remove_prefix(1);
			while (!value.empty() && value.back() == ' ')
				value.remove_suffix(1);
			if (EqualsIgnoringCase(name, "Content-Length"))
			{
				size_t parsed = 0;
				const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
				if (value.empty() || error != std::errc() || end != value.data() + value.size())
					return Error("Content-Length '{}' is not a number", value);
				length = parsed;
			}
			lineStart = lineEnd + 2;
		}
		if (!length)
			return Error("the message has no Content-Length header");
		if (*length > m_MaxMessageBytes)
			return Error("the message is {} bytes long; the limit is {}", *length, m_MaxMessageBytes);
		const size_t bodyStart = headerEnd + 4;
		if (m_Buffer.size() - bodyStart < *length)
			return std::optional<std::string>();
		std::string message = m_Buffer.substr(bodyStart, *length);
		m_Buffer.erase(0, bodyStart + *length);
		return std::optional<std::string>(std::move(message));
	}

	std::string DebugAdapterFraming::Frame(std::string_view payload)
	{
		return fmt::format("Content-Length: {}\r\n\r\n{}", payload.size(), payload);
	}

}
