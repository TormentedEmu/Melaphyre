#include "CliParams.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	namespace {

		CommandError Usage(std::string message, std::string hint = {})
		{
			return CommandError::Make(ErrorCode::InvalidParams, std::move(message), std::move(hint));
		}

		Expected<Json> ParseObject(const std::string& text, std::string_view origin)
		{
			JsonUtils::ParseFailure failure;
			Result<Json> json = JsonUtils::Parse(text, &failure);
			if (json.IsError())
				return Usage(fmt::format("{} is not valid JSON: {}", origin, failure.Message), "PowerShell 5 strips double quotes from arguments: use key=value pairs, @file.json or - (stdin) there.");
			if (!json->is_object())
				return Usage(fmt::format("{} must be a JSON object", origin));
			return std::move(*json);
		}

	}

	Expected<Json> CliParams::Parse(const std::vector<std::string>& arguments, const ReadFile& readFile, const ReadInput& readStdin)
	{
		if (arguments.empty())
			return Json::object();

		if (arguments.size() == 1)
		{
			const std::string& argument = arguments.front();
			if (argument == "-")
			{
				Result<std::string> input = readStdin();
				if (input.IsError())
					return Usage(fmt::format("Cannot read the parameters from stdin: {}", input.GetError()));
				return ParseObject(*input, "stdin");
			}
			if (argument.starts_with("@"))
			{
				Result<std::string> text = readFile(std::filesystem::path(argument.substr(1)));
				if (text.IsError())
					return Usage(fmt::format("Cannot read '{}': {}", argument.substr(1), text.GetError()));
				return ParseObject(*text, argument.substr(1));
			}
			if (argument.starts_with("{"))
				return ParseObject(argument, "the parameters");
		}

		Json params = Json::object();
		for (const std::string& argument : arguments)
		{
			const size_t equals = argument.find('=');
			if (equals == std::string::npos || equals == 0)
				return Usage(fmt::format("'{}' is not key=value", argument), "Pass one JSON object, @file.json, - (stdin), or key=value pairs such as name=Player position=[0,1,0].");
			const std::string key = argument.substr(0, equals);
			const std::string text = argument.substr(equals + 1);

			// A value that parses as JSON keeps its type (3, true, [0,1,0], "quoted"); anything else
			// is a string.
			Json value = text;
			if (Result<Json> parsed = JsonUtils::Parse(text); parsed.IsOk())
				value = std::move(*parsed);

			Json* target = &params;
			size_t start = 0;
			for (;;)
			{
				const size_t dot = key.find('.', start);
				const std::string segment = key.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
				if (segment.empty())
					return Usage(fmt::format("'{}' has an empty key segment", key));
				if (dot == std::string::npos)
				{
					if (target->contains(segment))
						return Usage(fmt::format("'{}' is given twice", key));
					(*target)[segment] = std::move(value);
					break;
				}
				Json& next = (*target)[segment];
				if (next.is_null())
					next = Json::object();
				if (!next.is_object())
					return Usage(fmt::format("'{}' is both a value and an object", key.substr(0, dot)));
				target = &next;
				start = dot + 1;
			}
		}
		return params;
	}

}
