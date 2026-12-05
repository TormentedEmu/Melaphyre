#pragma once

#include "Melaphyre/Core/Result.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// The JSON type of the command layer and the remote protocol. Keys keep their insertion order, so
	// reflected fields keep reflection order and schemas read in declaration order.
	using Json = nlohmann::ordered_json;

	// JSON helpers for untrusted input and wire output. Nothing here throws.
	class JsonUtils
	{
	public:
		// Nesting limit of every document the editor accepts (the serializer and our converters
		// recurse).
		static constexpr uint32_t MaxDepth = 64;
		// Members of one object in untrusted text (see Parse).
		static constexpr uint32_t MaxObjectMembers = 10000;

		struct ParseFailure
		{
			std::string Message;
			size_t Byte = 0; // offset of the error (1-based, as nlohmann reports it); 0 when unknown
		};

		// Parses a document; rejects nesting deeper than `maxDepth` before parsing.
		static Result<Json> Parse(std::string_view text, ParseFailure* failure = nullptr, uint32_t maxDepth = MaxDepth);
		// True when arrays/objects nest deeper than `maxDepth` (strings and escapes are skipped).
		static bool ExceedsDepth(std::string_view text, uint32_t maxDepth);
		// True when an object has more than `maxMembers` members.
		static bool ExceedsMemberLimit(std::string_view text, uint32_t maxMembers);

		// One line, invalid UTF-8 replaced by U+FFFD (strings from files may be malformed).
		static std::string Dump(const Json& json);
		static std::string DumpPretty(const Json& json, int indent = 2);

		// The engine's JSON (nlohmann::json, sorted keys) as the command layer's ordered JSON, with
		// every float rewritten to its shortest float text (0.1f prints as 0.1, not 0.10000000149011612).
		static Json FromEngine(const nlohmann::json& json);
		static nlohmann::json ToEngine(const Json& json);
		// A number as JSON: doubles that are exactly a float are rounded to the float's shortest text.
		static Json Number(double value);

		// Typed lookups that tolerate missing keys and wrong types.
		static const Json* Find(const Json& object, std::string_view key);
		static std::optional<std::string> GetString(const Json& object, std::string_view key);
		static std::optional<int64_t> GetInteger(const Json& object, std::string_view key);
		static std::optional<double> GetNumber(const Json& object, std::string_view key);
		static std::optional<bool> GetBool(const Json& object, std::string_view key);

		// RFC 7386 merge patch: objects merge recursively, null removes a key, everything else replaces.
		static void MergePatch(Json& target, const Json& patch);

		// JSON Pointer token escaping ("~" -> "~0", "/" -> "~1").
		static std::string EscapePointerToken(std::string_view token);
	};

	// Standard base64 (RFC 4648, with padding).
	class Base64
	{
	public:
		static std::string Encode(std::string_view bytes);
		// Rejects characters outside the alphabet and bad padding; whitespace is not allowed.
		static Result<std::string> Decode(std::string_view text);
	};

	// "Did you mean" support: candidates close to `input` (case-insensitive Damerau-Levenshtein
	// distance within `maxDistance`, or containing it), best first, at most `maxCount`.
	class Suggestions
	{
	public:
		static size_t Distance(std::string_view left, std::string_view right);
		static std::vector<std::string> Find(std::string_view input, const std::vector<std::string>& candidates, size_t maxCount = 5, size_t maxDistance = 2);
		// "'A', 'B' or 'C'".
		static std::string Join(const std::vector<std::string>& names);
	};

	// A time as ISO 8601 UTC with milliseconds ("2026-12-04T09:12:44.120Z"); default: now.
	std::string FormatUtcTimestamp(std::chrono::system_clock::time_point time);
	std::string FormatUtcTimestamp();

}
