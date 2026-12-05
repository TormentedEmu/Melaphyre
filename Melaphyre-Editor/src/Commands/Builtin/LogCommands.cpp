#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Core/StringUtils.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::BuiltinCommands {

	namespace {

		std::string_view LevelName(LogLevel level)
		{
			switch (level)
			{
				case LogLevel::Trace: return "trace";
				case LogLevel::Debug: return "debug";
				case LogLevel::Info: return "info";
				case LogLevel::Warning: return "warn";
				case LogLevel::Error: return "error";
				case LogLevel::Critical: return "critical";
			}
			return "info";
		}

		bool ContainsIgnoreCase(std::string_view text, std::string_view part)
		{
			if (part.empty())
				return true;
			auto lower = [](std::string_view value) {
				std::string result(value);
				for (char& character : result)
					character = StringUtils::ToLowerASCII(character);
				return result;
			};
			return lower(text).find(lower(part)) != std::string::npos;
		}

	}

	void RegisterLogCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "log.read", "Read the log")
			.Summary("Returns log entries after a sequence number (script errors, warnings, prints), optionally filtered by level, text or logger.")
			.Description("Poll with `since` = the previous `nextSeq` to see only new entries; to read only what comes after now, remember `latestSeq` and pass it as `since` later. `dropped` is true when entries after `since` were already overwritten (the buffer keeps the newest 8192). Script errors are logged with file:line and a traceback.")
			.Params(Schema::Object()
					.Property("since", Schema::Integer().Minimum(0).Default(0).Description("Return entries with a larger sequence number."))
					.Property("limit", Schema::Integer().Range(1, 5000).Default(200))
					.Property("levels", Schema::Array(Schema::Enum({ "trace", "debug", "info", "warn", "error", "critical" })).Description("Only these levels."))
					.Property("search", Schema::String().Description("Case-insensitive text the message must contain."))
					.Property("logger", Schema::Enum({ "Core", "App" }).Description("Core: engine messages and script errors; App: the editor, remote commands and script output (print, Debug.Log).")))
			.Result(Schema::Object()
					.Required("entries", Schema::Array(Schema::Object().Required("seq", Schema::Integer()).Required("time", Schema::String()).Required("level", Schema::String()).Required("logger", Schema::String()).Required("message", Schema::String())))
					.Required("nextSeq", Schema::Integer().Description("Pass as `since` next time."))
					.Required("latestSeq", Schema::Integer().Description("The newest entry's sequence number (0: none yet)."))
					.Required("counts", Schema::Object().Required("warn", Schema::Integer()).Required("error", Schema::Integer()).Description("Warnings and errors among the returned entries."))
					.Required("dropped", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Example("New errors since sequence 120", Json::parse(R"({"since":120,"levels":["error","critical"]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const Ref<LogBuffer>& buffer = Log::GetBuffer();
			if (!buffer)
				return CommandError::Make(ErrorCode::Unsupported, "Logging is not initialized");
			const uint64_t since = static_cast<uint64_t>(context.GetInteger("since"));
			const size_t limit = static_cast<size_t>(context.GetInteger("limit"));
			std::vector<std::string> levels;
			if (params.contains("levels"))
			{
				for (const Json& level : params["levels"])
					levels.push_back(level.get<std::string>());
			}
			const std::string search = context.GetString("search");
			const std::string logger = context.GetString("logger");

			const std::vector<LogEntry> entries = buffer->GetEntriesAfter(since);
			Json list = Json::array();
			uint64_t next = since;
			size_t warnings = 0;
			size_t errors = 0;
			for (const LogEntry& entry : entries)
			{
				if (list.size() >= limit)
					break;
				next = entry.Sequence;
				const std::string_view level = LevelName(entry.Level);
				if (!levels.empty() && std::find(levels.begin(), levels.end(), level) == levels.end())
					continue;
				if (!logger.empty() && entry.Logger != logger)
					continue;
				if (!ContainsIgnoreCase(entry.Message, search))
					continue;
				if (entry.Level == LogLevel::Warning)
					warnings++;
				else if (entry.Level >= LogLevel::Error)
					errors++;
				list.push_back(Json{ { "seq", entry.Sequence }, { "time", FormatUtcTimestamp(entry.Time) }, { "level", std::string(level) }, { "logger", entry.Logger }, { "message", entry.Message } });
			}
			if (list.size() < limit && !entries.empty())
				next = entries.back().Sequence;
			const bool dropped = since > 0 && !entries.empty() && entries.front().Sequence > since + 1;
			return Json{ { "entries", std::move(list) }, { "nextSeq", next }, { "latestSeq", buffer->GetLatestSequence() }, { "counts", Json{ { "warn", warnings }, { "error", errors } } }, { "dropped", dropped } };
		});

		CommandBuilder(registry, "log.clear", "Clear the log")
			.Summary("Removes every entry from the log buffer (sequence numbers keep counting).")
			.Result(Schema::Object().Required("nextSeq", Schema::Integer()))
			.Flags(CommandFlags::Idempotent)
			.Handler([](CommandContext&, const Json&) -> CommandResult {
			const Ref<LogBuffer>& buffer = Log::GetBuffer();
			if (!buffer)
				return CommandError::Make(ErrorCode::Unsupported, "Logging is not initialized");
			buffer->Clear();
			return Json{ { "nextSeq", buffer->GetLatestSequence() } };
		});
	}

}
