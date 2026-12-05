#pragma once

#include "Melaphyre/Core/Result.h"

#include <charconv>
#include <concepts>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace Melaphyre {

	// A small, strict command-line parser shared by the executables. Options are declared up front
	// and given as `--name`, `--name value` or `--name=value`; `--` ends option parsing. Unknown
	// options, repeated options, missing values and values given to flags are errors, so a typo
	// never silently changes behaviour. `--help` is always declared.
	//
	//   CommandLine commandLine("melaphyre", "Remote control for the Melaphyre editor.");
	//   commandLine.AddFlag("version", "Print the version and exit");
	//   commandLine.AddOption("port", "N", "Port of the editor to connect to");
	//   if (Result<void> parsed = commandLine.Parse(argc, argv); !parsed) ...
	class CommandLine
	{
	public:
		CommandLine(std::string programName, std::string description);

		// Declares `--name`, which takes no value.
		CommandLine& AddFlag(std::string name, std::string description);
		// Declares `--name <valueName>`, which requires a value.
		CommandLine& AddOption(std::string name, std::string valueName, std::string description);

		// Parses the arguments after the program name (argv[0] is skipped). Parse() may be called
		// once per CommandLine.
		Result<void> Parse(int argc, const char* const* argv);
		Result<void> Parse(const std::vector<std::string>& arguments);

		// Whether the flag or option was given.
		bool Has(std::string_view name) const;
		// The value of an option, std::nullopt when it was not given.
		std::optional<std::string> GetValue(std::string_view name) const;
		// Arguments that are not options, in order.
		const std::vector<std::string>& GetPositionalArguments() const { return m_PositionalArguments; }

		const std::string& GetProgramName() const { return m_ProgramName; }
		// Usage line, description and the aligned list of options.
		std::string GetHelpText() const;

		// Look for one option before the options are declared, with Parse()'s rules: arguments after
		// "--" are not options, and a value never starts with "--", so any "--name" before "--" is the
		// option itself. For settings that apply before an application declares its options (logging
		// in ApplicationMain); the full Parse() still validates the command line afterwards.
		static bool FindFlagEarly(int argc, const char* const* argv, std::string_view name);
		// The value of `--name value` or `--name=value`; std::nullopt when absent or without a value.
		static std::optional<std::string> FindValueEarly(int argc, const char* const* argv, std::string_view name);

		// Parses a whole string as a base-10 integer of type T; rejects signs on unsigned types,
		// trailing characters and out-of-range values.
		template<std::integral T>
		static Result<T> ParseInteger(std::string_view text)
		{
			T value{};
			const char* begin = text.data();
			const char* end = text.data() + text.size();
			const auto [position, error] = std::from_chars(begin, end, value);
			if (text.empty() || error == std::errc::invalid_argument || position != end)
				return Error("'{}' is not a whole number", text);
			if (error == std::errc::result_out_of_range)
				return Error("{} is out of range", text);
			return value;
		}
	private:
		struct OptionDefinition
		{
			std::string Name;
			std::string ValueName; // empty for flags
			std::string Description;
		};

		const OptionDefinition* FindDefinition(std::string_view name) const;
		CommandLine& Declare(OptionDefinition definition);
	private:
		std::string m_ProgramName;
		std::string m_Description;
		std::vector<OptionDefinition> m_Definitions;
		std::vector<std::pair<std::string, std::optional<std::string>>> m_GivenOptions;
		std::vector<std::string> m_PositionalArguments;
		bool m_Parsed = false;
	};

}
