#include "mppch.h"
#include "CommandLine.h"

#include <algorithm>

namespace Melaphyre {

	CommandLine::CommandLine(std::string programName, std::string description)
		: m_ProgramName(std::move(programName)), m_Description(std::move(description))
	{
		AddFlag("help", "Show this help and exit");
	}

	CommandLine& CommandLine::AddFlag(std::string name, std::string description)
	{
		return Declare({ std::move(name), std::string(), std::move(description) });
	}

	CommandLine& CommandLine::AddOption(std::string name, std::string valueName, std::string description)
	{
		MP_CORE_ASSERT(!valueName.empty(), "Option '--{}' needs a value name for the help text", name);
		return Declare({ std::move(name), std::move(valueName), std::move(description) });
	}

	CommandLine& CommandLine::Declare(OptionDefinition definition)
	{
		MP_CORE_ASSERT(!m_Parsed, "Options must be declared before Parse()");
		MP_CORE_ASSERT(!definition.Name.empty() && !definition.Name.starts_with('-'), "Option names are given without dashes: '{}'", definition.Name);
		MP_CORE_ASSERT(!FindDefinition(definition.Name), "Option '--{}' is declared twice", definition.Name);
		m_Definitions.push_back(std::move(definition));
		return *this;
	}

	Result<void> CommandLine::Parse(int argc, const char* const* argv)
	{
		std::vector<std::string> arguments;
		for (int i = 1; i < argc; i++)
			arguments.emplace_back(argv[i]);
		return Parse(arguments);
	}

	Result<void> CommandLine::Parse(const std::vector<std::string>& arguments)
	{
		MP_CORE_ASSERT(!m_Parsed, "CommandLine::Parse() may only be called once");
		m_Parsed = true;

		bool optionsEnded = false;
		for (size_t i = 0; i < arguments.size(); i++)
		{
			const std::string& argument = arguments[i];
			if (optionsEnded)
			{
				m_PositionalArguments.push_back(argument);
				continue;
			}

			if (argument == "--")
			{
				optionsEnded = true;
				continue;
			}

			if (!argument.starts_with("--"))
			{
				// "-x" is a mistyped option; "-" and negative numbers are ordinary arguments.
				if (argument.size() >= 2 && argument[0] == '-' && !(argument[1] >= '0' && argument[1] <= '9') && argument[1] != '.')
					return Error("Unknown option '{}'", argument);

				m_PositionalArguments.push_back(argument);
				continue;
			}

			const std::string_view body = std::string_view(argument).substr(2);
			const size_t equals = body.find('=');
			const std::string_view name = body.substr(0, equals);
			const OptionDefinition* definition = FindDefinition(name);
			if (!definition)
				return Error("Unknown option '--{}'", name);

			const bool alreadyGiven = std::any_of(m_GivenOptions.begin(), m_GivenOptions.end(), [&](const auto& given) { return given.first == name; });
			if (alreadyGiven)
				return Error("Option '--{}' is given more than once", name);

			std::optional<std::string> value;
			if (definition->ValueName.empty())
			{
				if (equals != std::string_view::npos)
					return Error("Option '--{}' does not take a value", name);
			}
			else if (equals != std::string_view::npos)
			{
				value = std::string(body.substr(equals + 1));
			}
			else
			{
				if (i + 1 >= arguments.size() || arguments[i + 1].starts_with("--"))
					return Error("Option '--{}' requires a value <{}>", name, definition->ValueName);
				value = arguments[++i];
			}

			m_GivenOptions.emplace_back(std::string(name), std::move(value));
		}
		return {};
	}

	bool CommandLine::Has(std::string_view name) const
	{
		MP_CORE_ASSERT(FindDefinition(name), "Option '--{}' was never declared", name);
		return std::any_of(m_GivenOptions.begin(), m_GivenOptions.end(), [&](const auto& given) { return given.first == name; });
	}

	std::optional<std::string> CommandLine::GetValue(std::string_view name) const
	{
		MP_CORE_ASSERT(FindDefinition(name), "Option '--{}' was never declared", name);
		for (const auto& [givenName, value] : m_GivenOptions)
		{
			if (givenName == name)
				return value;
		}
		return std::nullopt;
	}

	std::string CommandLine::GetHelpText() const
	{
		std::vector<std::pair<std::string, const OptionDefinition*>> rows;
		size_t width = 0;
		for (const OptionDefinition& definition : m_Definitions)
		{
			std::string syntax = "--" + definition.Name;
			if (!definition.ValueName.empty())
				syntax += " <" + definition.ValueName + ">";
			width = std::max(width, syntax.size());
			rows.emplace_back(std::move(syntax), &definition);
		}
		std::sort(rows.begin(), rows.end(), [](const auto& left, const auto& right) { return left.second->Name < right.second->Name; });

		std::string text = fmt::format("Usage: {} [options]\n", m_ProgramName);
		if (!m_Description.empty())
			text += fmt::format("\n{}\n", m_Description);
		text += "\nOptions:\n";
		for (const auto& [syntax, definition] : rows)
			text += fmt::format("  {:<{}}  {}\n", syntax, width, definition->Description);
		return text;
	}

	bool CommandLine::FindFlagEarly(int argc, const char* const* argv, std::string_view name)
	{
		for (int i = 1; i < argc; i++)
		{
			const std::string_view argument = argv[i];
			if (argument == "--")
				return false;
			if (argument.starts_with("--") && argument.substr(2) == name)
				return true;
		}
		return false;
	}

	std::optional<std::string> CommandLine::FindValueEarly(int argc, const char* const* argv, std::string_view name)
	{
		for (int i = 1; i < argc; i++)
		{
			const std::string_view argument = argv[i];
			if (argument == "--")
				return std::nullopt;
			if (!argument.starts_with("--"))
				continue;
			const std::string_view body = argument.substr(2);
			if (body == name)
			{
				if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with("--"))
					return std::nullopt;
				return std::string(argv[i + 1]);
			}
			if (body.size() > name.size() && body.starts_with(name) && body[name.size()] == '=')
				return std::string(body.substr(name.size() + 1));
		}
		return std::nullopt;
	}

	const CommandLine::OptionDefinition* CommandLine::FindDefinition(std::string_view name) const
	{
		for (const OptionDefinition& definition : m_Definitions)
		{
			if (definition.Name == name)
				return &definition;
		}
		return nullptr;
	}

}
