#include "LineFramer.h"

namespace Melaphyre {

	LineFramer::LineFramer(size_t maxLineBytes)
		: m_MaxLineBytes(maxLineBytes)
	{
	}

	void LineFramer::Append(std::string_view bytes, const std::function<void(std::string_view line)>& onLine, const std::function<void()>& onOverflow)
	{
		while (!bytes.empty())
		{
			const size_t newline = bytes.find('\n');
			const std::string_view chunk = bytes.substr(0, newline);
			bytes = newline == std::string_view::npos ? std::string_view() : bytes.substr(newline + 1);
			const bool complete = newline != std::string_view::npos;

			if (m_Discarding)
			{
				// Skip the rest of an oversized line.
				if (complete)
					m_Discarding = false;
				continue;
			}

			if (m_Buffer.size() + chunk.size() > m_MaxLineBytes)
			{
				m_Buffer.clear();
				m_Discarding = !complete;
				onOverflow();
				continue;
			}
			m_Buffer.append(chunk);
			if (!complete)
				continue;

			std::string_view line = m_Buffer;
			if (!line.empty() && line.back() == '\r')
				line.remove_suffix(1);
			if (!line.empty())
				onLine(line);
			m_Buffer.clear();
		}
	}

	std::optional<std::string> LineFramer::TakeRemainder()
	{
		if (m_Discarding || m_Buffer.empty())
		{
			m_Buffer.clear();
			m_Discarding = false;
			return std::nullopt;
		}
		std::string rest = std::move(m_Buffer);
		m_Buffer.clear();
		if (!rest.empty() && rest.back() == '\r')
			rest.pop_back();
		return rest.empty() ? std::nullopt : std::optional<std::string>(std::move(rest));
	}

}
