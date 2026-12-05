#include <doctest/doctest.h>

#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Core/Unicode.h"

#include <cstring>
#include <iterator>
#include <unordered_set>

using namespace Melaphyre;

TEST_SUITE("Core")
{
	TEST_CASE("UUID: generated values are unique and non-zero")
	{
		std::unordered_set<UUID> seen;
		for (int i = 0; i < 10000; i++)
		{
			const UUID uuid;
			CHECK(static_cast<uint64_t>(uuid) != 0);
			CHECK(seen.insert(uuid).second);
		}
	}

	TEST_CASE("UUID: explicit values round-trip")
	{
		constexpr UUID uuid(0x0123456789ABCDEFull);
		CHECK(static_cast<uint64_t>(uuid) == 0x0123456789ABCDEFull);
		CHECK(std::hash<UUID>()(uuid) == std::hash<UUID>()(UUID(0x0123456789ABCDEFull)));
	}

	TEST_CASE("Hash: FNV-1a 64 matches reference values")
	{
		CHECK(Hash::FNV1a64("") == 0xcbf29ce484222325ull);
		CHECK(Hash::FNV1a64("a") == 0xaf63dc4c8601ec8cull);
		CHECK(Hash::FNV1a64("foobar") == 0x85944171f73967e8ull);

		const uint8_t bytes[] = { 'f', 'o', 'o', 'b', 'a', 'r' };
		CHECK(Hash::FNV1a64(std::span<const uint8_t>(bytes)) == Hash::FNV1a64("foobar"));
		static_assert(Hash::FNV1a64("a") == 0xaf63dc4c8601ec8cull, "FNV1a64 must be constexpr");
	}

	TEST_CASE("Buffer: ScopedBuffer owns, copies and moves its bytes")
	{
		const char text[] = "Melaphyre";
		ScopedBuffer copy = ScopedBuffer::Copy(text, sizeof(text));
		REQUIRE(copy.Size() == sizeof(text));
		CHECK(std::memcmp(copy.Data(), text, sizeof(text)) == 0);

		ScopedBuffer moved = std::move(copy);
		CHECK(moved.Size() == sizeof(text));
		CHECK(copy.Size() == 0);
		CHECK(std::memcmp(moved.Data(), text, sizeof(text)) == 0);

		ScopedBuffer empty;
		CHECK(empty.Size() == 0);
	}

	TEST_CASE("Result: values and errors")
	{
		Result<int> value = 42;
		REQUIRE(value.IsOk());
		CHECK(*value == 42);
		CHECK(value.ValueOr(7) == 42);

		Result<int> error = Error("bad {}", "input");
		REQUIRE(error.IsError());
		CHECK(error.GetError() == "bad input");
		CHECK(error.ValueOr(7) == 7);

		Result<void> success;
		CHECK(success.IsOk());
		Result<void> failure = Error("failed");
		CHECK(failure.IsError());
		CHECK(failure.GetError() == "failed");

		Result<std::string> moved = std::string("text");
		CHECK(std::move(moved).GetValue() == "text");
	}

	TEST_CASE("Unicode: UTF-8 and wide strings round-trip, invalid input is replaced")
	{
		const std::string text = "Melaphyre \xC3\xA9\xE2\x82\xAC\xF0\x9F\x8E\xAE"; // é € 🎮
		CHECK(Unicode::ToUTF8(Unicode::ToWide(text)) == text);
		CHECK(Unicode::ToUTF8(Unicode::ToWide("")) == "");

		const std::wstring invalid = Unicode::ToWide("a\xFF"
													 "b");
		REQUIRE(invalid.size() == 3);
		CHECK(static_cast<char32_t>(invalid[1]) == Unicode::ReplacementCharacter);
	}

	TEST_CASE("CommandLine: flags, options, positionals and errors")
	{
		CommandLine commandLine("tool", "A tool.");
		commandLine.AddFlag("verbose", "Talk more");
		commandLine.AddOption("frames", "N", "Frame count");

		SUBCASE("valid arguments")
		{
			REQUIRE(commandLine.Parse(std::vector<std::string>{ "--verbose", "--frames", "12", "input.txt" }).IsOk());
			CHECK(commandLine.Has("verbose"));
			CHECK(commandLine.Has("frames"));
			CHECK(commandLine.GetValue("frames") == "12");
			REQUIRE(commandLine.GetPositionalArguments().size() == 1);
			CHECK(commandLine.GetPositionalArguments()[0] == "input.txt");
			CHECK_FALSE(commandLine.Has("help"));
		}

		SUBCASE("unknown option")
		{
			CHECK(commandLine.Parse(std::vector<std::string>{ "--nope" }).IsError());
		}

		SUBCASE("missing option value")
		{
			CHECK(commandLine.Parse(std::vector<std::string>{ "--frames" }).IsError());
		}

		SUBCASE("help text lists every option")
		{
			const std::string help = commandLine.GetHelpText();
			CHECK(help.find("--verbose") != std::string::npos);
			CHECK(help.find("--frames") != std::string::npos);
			CHECK(help.find("--help") != std::string::npos);
		}
	}

	TEST_CASE("CommandLine: options are found early with the rules of Parse")
	{
		// argv[0] is the program; "--" ends the options; a value never starts with "--".
		const char* arguments[] = { "tool", "--headless", "--log-file", "a.log", "--scene=Level.scene", "--", "--version", "--frames=3" };
		const int count = static_cast<int>(std::size(arguments));
		CHECK(CommandLine::FindFlagEarly(count, arguments, "headless"));
		CHECK_FALSE(CommandLine::FindFlagEarly(count, arguments, "version"));
		CHECK_FALSE(CommandLine::FindFlagEarly(count, arguments, "log"));
		CHECK_FALSE(CommandLine::FindFlagEarly(count, arguments, "tool"));
		CHECK(CommandLine::FindValueEarly(count, arguments, "log-file") == "a.log");
		CHECK(CommandLine::FindValueEarly(count, arguments, "scene") == "Level.scene");
		CHECK_FALSE(CommandLine::FindValueEarly(count, arguments, "frames").has_value());
		CHECK_FALSE(CommandLine::FindValueEarly(count, arguments, "log").has_value());

		// A missing value is no value; an empty one is (Parse reports both).
		const char* missing[] = { "tool", "--log-file", "--headless" };
		CHECK_FALSE(CommandLine::FindValueEarly(3, missing, "log-file").has_value());
		const char* last[] = { "tool", "--log-file" };
		CHECK_FALSE(CommandLine::FindValueEarly(2, last, "log-file").has_value());
		const char* empty[] = { "tool", "--log-file=" };
		CHECK(CommandLine::FindValueEarly(2, empty, "log-file") == "");
		CHECK_FALSE(CommandLine::FindFlagEarly(1, arguments, "headless"));
	}

	TEST_CASE("CommandLine: integer parsing")
	{
		CHECK(*CommandLine::ParseInteger<int>("42") == 42);
		CHECK(*CommandLine::ParseInteger<int>("-7") == -7);
		CHECK(CommandLine::ParseInteger<int>("").IsError());
		CHECK(CommandLine::ParseInteger<int>("12x").IsError());
		CHECK(CommandLine::ParseInteger<uint8_t>("300").IsError());
		CHECK(CommandLine::ParseInteger<uint32_t>("-1").IsError());
	}
}
