#include "mppch.h"
#include "LogBuffer.h"

#include "Melaphyre/Core/Assert.h"

namespace Melaphyre {

	namespace {

		LogLevel ToLogLevel(spdlog::level::level_enum level)
		{
			switch (level)
			{
				case spdlog::level::trace: return LogLevel::Trace;
				case spdlog::level::debug: return LogLevel::Debug;
				case spdlog::level::info: return LogLevel::Info;
				case spdlog::level::warn: return LogLevel::Warning;
				case spdlog::level::err: return LogLevel::Error;
				case spdlog::level::critical: return LogLevel::Critical;
				case spdlog::level::off:
				case spdlog::level::n_levels: break;
			}
			return LogLevel::Critical;
		}

	}

	std::string_view LogLevelToString(LogLevel level)
	{
		switch (level)
		{
			case LogLevel::Trace: return "Trace";
			case LogLevel::Debug: return "Debug";
			case LogLevel::Info: return "Info";
			case LogLevel::Warning: return "Warning";
			case LogLevel::Error: return "Error";
			case LogLevel::Critical: return "Critical";
		}
		return "Unknown";
	}

	LogBuffer::LogBuffer(size_t capacity)
		: m_Capacity(capacity)
	{
		MP_CORE_ASSERT(capacity > 0, "A LogBuffer needs room for at least one entry");
	}

	std::vector<LogEntry> LogBuffer::GetEntriesAfter(uint64_t sequence, size_t maxCount) const
	{
		std::scoped_lock lock(m_Mutex);

		std::vector<LogEntry> entries;
		const size_t count = m_Entries.size();
		if (count == 0)
			return entries;

		// Sequence numbers in the ring are consecutive, oldest first.
		const uint64_t oldestSequence = m_NextSequence - count;
		const size_t skip = sequence < oldestSequence ? 0 : static_cast<size_t>(std::min<uint64_t>(sequence - oldestSequence + 1, count));
		const size_t available = count - skip;
		entries.reserve(std::min(available, maxCount));
		for (size_t i = skip; i < count && entries.size() < maxCount; i++)
			entries.push_back(m_Entries[(m_Start + i) % count]);
		return entries;
	}

	uint64_t LogBuffer::GetLatestSequence() const
	{
		std::scoped_lock lock(m_Mutex);
		return m_NextSequence - 1;
	}

	size_t LogBuffer::GetSize() const
	{
		std::scoped_lock lock(m_Mutex);
		return m_Entries.size();
	}

	void LogBuffer::Clear()
	{
		std::scoped_lock lock(m_Mutex);
		m_Entries.clear();
		m_Start = 0;
	}

	void LogBuffer::log(const spdlog::details::log_msg& message)
	{
		LogEntry entry;
		entry.Level = ToLogLevel(message.level);
		entry.Logger.assign(message.logger_name.data(), message.logger_name.size());
		entry.Message.assign(message.payload.data(), message.payload.size());
		entry.Time = message.time;

		std::scoped_lock lock(m_Mutex);
		entry.Sequence = m_NextSequence++;
		if (m_Entries.size() < m_Capacity)
		{
			m_Entries.push_back(std::move(entry));
		}
		else
		{
			m_Entries[m_Start] = std::move(entry);
			m_Start = (m_Start + 1) % m_Capacity;
		}
	}

	void LogBuffer::flush()
	{
		// Entries are in memory; there is nothing to flush.
	}

	void LogBuffer::set_pattern(const std::string&)
	{
		// Entries keep the raw message; formatting is up to the reader.
	}

	void LogBuffer::set_formatter(std::unique_ptr<spdlog::formatter>)
	{
		// Entries keep the raw message; formatting is up to the reader.
	}

}
