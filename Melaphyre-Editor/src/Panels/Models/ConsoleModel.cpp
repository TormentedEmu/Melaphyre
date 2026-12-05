#include "ConsoleModel.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <tuple>

namespace Melaphyre {

	namespace {

		std::string Lower(std::string_view text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return lower;
		}

		bool IsPathCharacter(char c)
		{
			const unsigned char u = static_cast<unsigned char>(c);
			return std::isalnum(u) || c == '/' || c == '\\' || c == '_' || c == '-' || c == '.' || u >= 0x80;
		}

		bool PassesLevel(LogLevel level, const ConsoleFilter& filter)
		{
			switch (level)
			{
				case LogLevel::Trace:
				case LogLevel::Debug:
				case LogLevel::Info: return filter.Info;
				case LogLevel::Warning: return filter.Warnings;
				case LogLevel::Error:
				case LogLevel::Critical: return filter.Errors;
			}
			return true;
		}

		constexpr std::string_view ScriptExtensions[] = { ".lua:", ".cs:" };
		constexpr size_t MaxLineDigits = 9;

	}

	ConsolePollResult ConsoleModel::Poll(const LogBuffer& buffer)
	{
		ConsolePollResult result;
		if (buffer.GetLatestSequence() <= m_LastSequence)
			return result;
		const std::vector<LogEntry> entries = buffer.GetEntriesAfter(m_LastSequence, Capacity);
		for (const LogEntry& entry : entries)
		{
			Add(entry);
			if (entry.Level == LogLevel::Error || entry.Level == LogLevel::Critical)
				result.Errors++;
		}
		result.Added = entries.size();
		return result;
	}

	void ConsoleModel::Add(const LogEntry& entry)
	{
		ConsoleEntry added;
		added.Sequence = entry.Sequence;
		added.Level = entry.Level;
		added.Source = ClassifySource(entry.Logger, entry.Message);
		added.Message = entry.Message;
		added.Time = entry.Time;
		added.Location = FindSourceLocation(entry.Message);
		m_LastSequence = std::max(m_LastSequence, entry.Sequence);
		Count(entry.Level, 1);
		m_Entries.push_back(std::move(added));
		while (m_Entries.size() > Capacity)
		{
			Count(m_Entries.front().Level, -1);
			m_Entries.pop_front();
		}
		m_Version++;
	}

	void ConsoleModel::Clear()
	{
		m_Entries.clear();
		m_InfoCount = 0;
		m_WarningCount = 0;
		m_ErrorCount = 0;
		m_Version++;
	}

	void ConsoleModel::Count(LogLevel level, int delta)
	{
		uint32_t* counter = &m_InfoCount;
		if (level == LogLevel::Warning)
			counter = &m_WarningCount;
		else if (level == LogLevel::Error || level == LogLevel::Critical)
			counter = &m_ErrorCount;
		*counter = static_cast<uint32_t>(static_cast<int64_t>(*counter) + delta);
	}

	const std::vector<ConsoleRow>& ConsoleModel::GetRows(const ConsoleFilter& filter)
	{
		if (m_RowsVersion == m_Version && m_RowsFilter == filter)
			return m_Rows;
		m_Rows.clear();
		m_RowsFilter = filter;
		m_RowsVersion = m_Version;

		// Collapse groups by (level, source, message); the row shows the first entry and the count.
		std::map<std::tuple<LogLevel, ConsoleSource, std::string_view>, size_t> groups;
		for (size_t i = 0; i < m_Entries.size(); i++)
		{
			const ConsoleEntry& entry = m_Entries[i];
			if (!PassesLevel(entry.Level, filter) || (filter.Sources & (1u << static_cast<uint32_t>(entry.Source))) == 0)
				continue;
			if (!filter.Search.empty() && !MatchesSearch(entry.Message, filter.Search))
				continue;
			if (filter.Collapse)
			{
				const auto key = std::make_tuple(entry.Level, entry.Source, std::string_view(entry.Message));
				if (const auto group = groups.find(key); group != groups.end())
				{
					m_Rows[group->second].Count++;
					continue;
				}
				groups.emplace(key, m_Rows.size());
			}
			m_Rows.push_back({ i, 1 });
		}
		return m_Rows;
	}

	std::optional<SourceLocation> ConsoleModel::FindSourceLocation(std::string_view message)
	{
		for (std::string_view extension : ScriptExtensions)
		{
			size_t search = 0;
			while (true)
			{
				const size_t found = message.find(extension, search);
				if (found == std::string_view::npos)
					break;
				search = found + 1;
				// The line number right after the colon; a longer digit run than a line number can have (and a
				// uint32_t can hold) is something else.
				size_t digits = found + extension.size();
				uint32_t line = 0;
				size_t count = 0;
				while (digits < message.size() && std::isdigit(static_cast<unsigned char>(message[digits])) && count < MaxLineDigits)
				{
					line = line * 10 + static_cast<uint32_t>(message[digits] - '0');
					digits++;
					count++;
				}
				if (count == 0 || (digits < message.size() && std::isdigit(static_cast<unsigned char>(message[digits]))))
					continue;
				// The path: walk back over path characters (paths with spaces are not recognized).
				size_t start = found;
				while (start > 0 && IsPathCharacter(message[start - 1]))
					start--;
				const std::string_view file = message.substr(start, found + extension.size() - 1 - start);
				if (file.empty() || file.front() == '.')
					continue;
				return SourceLocation{ std::string(file), line };
			}
		}
		return std::nullopt;
	}

	ConsoleSource ConsoleModel::ClassifySource(std::string_view logger, std::string_view message)
	{
		if (message.starts_with("[rpc]"))
			return ConsoleSource::Remote;
		if (FindSourceLocation(message) || message.starts_with("[Lua]") || message.starts_with("Lua"))
			return ConsoleSource::Script;
		if (logger == "App")
			return ConsoleSource::Editor;
		return ConsoleSource::Engine;
	}

	bool ConsoleModel::MatchesSearch(std::string_view message, std::string_view search)
	{
		const std::string text = Lower(message);
		size_t i = 0;
		while (i < search.size())
		{
			if (std::isspace(static_cast<unsigned char>(search[i])))
			{
				i++;
				continue;
			}
			bool exclude = false;
			if (search[i] == '-')
			{
				// A lone "-" is an exclusion still being typed: it matches everything until the word follows.
				if (i + 1 >= search.size() || std::isspace(static_cast<unsigned char>(search[i + 1])))
				{
					i++;
					continue;
				}
				exclude = true;
				i++;
			}
			std::string term;
			if (search[i] == '"')
			{
				const size_t end = search.find('"', i + 1);
				term = Lower(search.substr(i + 1, end == std::string_view::npos ? std::string_view::npos : end - i - 1));
				i = end == std::string_view::npos ? search.size() : end + 1;
			}
			else
			{
				size_t end = i;
				while (end < search.size() && !std::isspace(static_cast<unsigned char>(search[end])))
					end++;
				term = Lower(search.substr(i, end - i));
				i = end;
			}
			if (term.empty())
				continue;
			const bool found = text.find(term) != std::string::npos;
			if (found == exclude)
				return false;
		}
		return true;
	}

}
