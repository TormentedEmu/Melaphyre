#pragma once

#include <spdlog/sinks/sink.h>

#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	enum class LogLevel : uint8_t
	{
		Trace = 0,
		Debug,
		Info,
		Warning,
		Error,
		Critical
	};

	std::string_view LogLevelToString(LogLevel level);

	struct LogEntry
	{
		uint64_t Sequence = 0;
		LogLevel Level = LogLevel::Info;
		std::string Logger;
		std::string Message;
		std::chrono::system_clock::time_point Time;
	};

	// Thread-safe in-memory ring buffer of recent log messages, attached to the engine loggers as a
	// spdlog sink. Every message gets a sequence number one higher than the previous one; numbers
	// never repeat, also not across Clear(), so readers such as the editor console and the remote
	// log commands poll for "everything after sequence N". When the buffer is full the oldest entry
	// is dropped. Entries keep the raw message and its metadata, so set_pattern() and
	// set_formatter() have no effect on this sink.
	class LogBuffer final : public spdlog::sinks::sink
	{
	public:
		explicit LogBuffer(size_t capacity);

		// Entries with a sequence number greater than `sequence`, oldest first, at most `maxCount`.
		std::vector<LogEntry> GetEntriesAfter(uint64_t sequence, size_t maxCount = std::numeric_limits<size_t>::max()) const;
		// Sequence number of the newest entry ever added, 0 when nothing has been logged yet.
		uint64_t GetLatestSequence() const;
		size_t GetSize() const;
		size_t GetCapacity() const { return m_Capacity; }
		// Removes every entry. Sequence numbering continues where it was.
		void Clear();

		// spdlog::sinks::sink
		void log(const spdlog::details::log_msg& message) override;
		void flush() override;
		void set_pattern(const std::string& pattern) override;
		void set_formatter(std::unique_ptr<spdlog::formatter> formatter) override;
	private:
		const size_t m_Capacity;
		mutable std::mutex m_Mutex;
		std::vector<LogEntry> m_Entries; // ring storage; grows up to m_Capacity
		size_t m_Start = 0;              // index of the oldest entry once the ring is full
		uint64_t m_NextSequence = 1;
	};

}
