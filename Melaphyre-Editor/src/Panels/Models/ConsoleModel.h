#pragma once

#include "Melaphyre/Core/LogBuffer.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	enum class ConsoleSource : uint8_t
	{
		Engine = 0,
		Editor,
		Script,
		Remote
	};

	struct SourceLocation
	{
		std::string File; // as written in the message ("Assets/Scripts/Player.lua")
		uint32_t Line = 0;

		bool operator==(const SourceLocation&) const = default;
	};

	struct ConsoleEntry
	{
		uint64_t Sequence = 0;
		LogLevel Level = LogLevel::Info;
		ConsoleSource Source = ConsoleSource::Engine;
		std::string Message;
		std::chrono::system_clock::time_point Time;
		std::optional<SourceLocation> Location;
	};

	// A row of the visible list: an entry, and in collapse mode how many identical entries it stands for.
	struct ConsoleRow
	{
		size_t Entry = 0;
		uint32_t Count = 1;
	};

	struct ConsoleFilter
	{
		bool Info = true;     // trace, debug and info
		bool Warnings = true;
		bool Errors = true;   // errors and critical
		bool Collapse = false;
		std::string Search;   // words AND, -word excludes, "quoted phrase"
		uint32_t Sources = 0xFFu; // bit per ConsoleSource

		bool operator==(const ConsoleFilter&) const = default;
	};

	// What one ConsoleModel::Poll copied.
	struct ConsolePollResult
	{
		size_t Added = 0;
		size_t Errors = 0; // errors and critical messages among them (the Console's error pause)
	};

	// The Console's entries without ImGui (Docs/Design/Editor.md §13.4): copies new log entries from the
	// engine's LogBuffer by sequence number into a bounded ring, keeps counts per level, groups identical
	// entries in collapse mode, filters by level, source and search text, and finds file:line locations in
	// messages (script errors) for click-to-open.
	class ConsoleModel
	{
	public:
		static constexpr size_t Capacity = 10000;

		// Copies entries newer than the last poll (never again after Clear). The error count of the result
		// is counted among the new entries: at capacity the level counts also drop with evicted entries.
		ConsolePollResult Poll(const LogBuffer& buffer);
		// Adds one entry (tests and Poll).
		void Add(const LogEntry& entry);
		void Clear();

		const std::deque<ConsoleEntry>& GetEntries() const { return m_Entries; }
		// The visible rows for a filter (cached until entries or the filter change).
		const std::vector<ConsoleRow>& GetRows(const ConsoleFilter& filter);
		uint32_t GetInfoCount() const { return m_InfoCount; }
		uint32_t GetWarningCount() const { return m_WarningCount; }
		uint32_t GetErrorCount() const { return m_ErrorCount; }
		uint64_t GetLastSequence() const { return m_LastSequence; }
		uint64_t GetVersion() const { return m_Version; }

		// "Assets/Scripts/Player.lua:12" or "Plugins/Game/Player.cs:40" (also "...lua:12:"; "[string ...]:12"
		// is not a file) in a message. Line numbers have at most 9 digits; longer runs are not locations.
		static std::optional<SourceLocation> FindSourceLocation(std::string_view message);
		static ConsoleSource ClassifySource(std::string_view logger, std::string_view message);
		// The search rules of the toolbar's filter field: words AND (case-insensitive), "-word" excludes,
		// "a phrase" in quotes (an unclosed quote runs to the end); a lone "-" is ignored.
		static bool MatchesSearch(std::string_view message, std::string_view search);
	private:
		void Count(LogLevel level, int delta);
	private:
		std::deque<ConsoleEntry> m_Entries;
		uint64_t m_LastSequence = 0;
		uint32_t m_InfoCount = 0;
		uint32_t m_WarningCount = 0;
		uint32_t m_ErrorCount = 0;
		uint64_t m_Version = 0;

		std::vector<ConsoleRow> m_Rows;
		ConsoleFilter m_RowsFilter;
		uint64_t m_RowsVersion = ~0ull;
	};

}
