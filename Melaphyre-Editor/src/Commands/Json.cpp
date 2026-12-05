#include "Json.h"

#include "Melaphyre/Core/StringUtils.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace Melaphyre {

	namespace {

		Json ConvertFromEngine(const nlohmann::json& json)
		{
			switch (json.type())
			{
				case nlohmann::json::value_t::object:
				{
					Json object = Json::object();
					for (const auto& [key, value] : json.items())
						object[key] = ConvertFromEngine(value);
					return object;
				}
				case nlohmann::json::value_t::array:
				{
					Json array = Json::array();
					for (const nlohmann::json& element : json)
						array.push_back(ConvertFromEngine(element));
					return array;
				}
				case nlohmann::json::value_t::string: return json.get<std::string>();
				case nlohmann::json::value_t::boolean: return json.get<bool>();
				case nlohmann::json::value_t::number_integer: return json.get<int64_t>();
				case nlohmann::json::value_t::number_unsigned: return json.get<uint64_t>();
				case nlohmann::json::value_t::number_float: return JsonUtils::Number(json.get<double>());
				default: return nullptr;
			}
		}

		nlohmann::json ConvertToEngine(const Json& json)
		{
			switch (json.type())
			{
				case Json::value_t::object:
				{
					nlohmann::json object = nlohmann::json::object();
					for (const auto& [key, value] : json.items())
						object[key] = ConvertToEngine(value);
					return object;
				}
				case Json::value_t::array:
				{
					nlohmann::json array = nlohmann::json::array();
					for (const Json& element : json)
						array.push_back(ConvertToEngine(element));
					return array;
				}
				case Json::value_t::string: return json.get<std::string>();
				case Json::value_t::boolean: return json.get<bool>();
				case Json::value_t::number_integer: return json.get<int64_t>();
				case Json::value_t::number_unsigned: return json.get<uint64_t>();
				case Json::value_t::number_float: return json.get<double>();
				default: return nullptr;
			}
		}

		constexpr std::string_view Base64Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

		int Base64Value(char character)
		{
			if (character >= 'A' && character <= 'Z')
				return character - 'A';
			if (character >= 'a' && character <= 'z')
				return character - 'a' + 26;
			if (character >= '0' && character <= '9')
				return character - '0' + 52;
			if (character == '+')
				return 62;
			if (character == '/')
				return 63;
			return -1;
		}

	}

	Result<Json> JsonUtils::Parse(std::string_view text, ParseFailure* failure, uint32_t maxDepth)
	{
		auto fail = [failure](std::string message, size_t byte) -> Result<Json> {
			if (failure)
				*failure = { message, byte };
			return Error(std::move(message));
		};

		if (ExceedsDepth(text, maxDepth))
			return fail(fmt::format("the document is nested deeper than {} levels", maxDepth), 0);
		// The ordered object type checks every insert against all earlier keys (O(n^2) per
		// object): bound the members before parsing untrusted text.
		if (ExceedsMemberLimit(text, MaxObjectMembers))
			return fail(fmt::format("an object has more than {} members", MaxObjectMembers), 0);
		try
		{
			return Json::parse(text.begin(), text.end());
		}
		catch (const nlohmann::json::parse_error& error)
		{
			return fail(error.what(), error.byte);
		}
		catch (const nlohmann::json::exception& error)
		{
			return fail(error.what(), 0);
		}
	}

	bool JsonUtils::ExceedsDepth(std::string_view text, uint32_t maxDepth)
	{
		uint32_t depth = 0;
		bool inString = false;
		for (size_t i = 0; i < text.size(); i++)
		{
			const char character = text[i];
			if (inString)
			{
				if (character == '\\')
					i++; // the escaped character cannot end the string
				else if (character == '"')
					inString = false;
				continue;
			}
			if (character == '"')
				inString = true;
			else if (character == '[' || character == '{')
			{
				if (++depth > maxDepth)
					return true;
			}
			else if ((character == ']' || character == '}') && depth > 0)
				depth--;
		}
		return false;
	}

	bool JsonUtils::ExceedsMemberLimit(std::string_view text, uint32_t maxMembers)
	{
		// Members per object, counted by the commas at its level (arrays push a marker).
		constexpr uint32_t ArrayMarker = ~0u;
		std::vector<uint32_t> members;
		bool inString = false;
		for (size_t i = 0; i < text.size(); i++)
		{
			const char character = text[i];
			if (inString)
			{
				if (character == '\\')
					i++;
				else if (character == '"')
					inString = false;
				continue;
			}
			if (character == '"')
				inString = true;
			else if (character == '{')
				members.push_back(1);
			else if (character == '[')
				members.push_back(ArrayMarker);
			else if ((character == '}' || character == ']') && !members.empty())
				members.pop_back();
			else if (character == ',' && !members.empty() && members.back() != ArrayMarker && ++members.back() > maxMembers)
				return true;
		}
		return false;
	}

	std::string JsonUtils::Dump(const Json& json)
	{
		return json.dump(-1, ' ', false, Json::error_handler_t::replace);
	}

	std::string JsonUtils::DumpPretty(const Json& json, int indent)
	{
		return json.dump(indent, ' ', false, Json::error_handler_t::replace);
	}

	Json JsonUtils::FromEngine(const nlohmann::json& json)
	{
		return ConvertFromEngine(json);
	}

	nlohmann::json JsonUtils::ToEngine(const Json& json)
	{
		return ConvertToEngine(json);
	}

	Json JsonUtils::Number(double value)
	{
		if (!std::isfinite(value))
			return nullptr;
		if (std::abs(value) <= static_cast<double>(std::numeric_limits<float>::max()))
		{
			const float asFloat = static_cast<float>(value);
			if (static_cast<double>(asFloat) == value)
			{
				// The shortest text that reads back as this float, as a double ("0.1").
				// Json::parse reads numbers independently of the C locale (strtod does not).
				const std::string text = fmt::format("{}", asFloat);
				const Json parsed = Json::parse(text, nullptr, false);
				return parsed.is_number() ? parsed.get<double>() : value;
			}
		}
		return value;
	}

	const Json* JsonUtils::Find(const Json& object, std::string_view key)
	{
		if (!object.is_object())
			return nullptr;
		const auto it = object.find(key);
		return it == object.end() ? nullptr : &*it;
	}

	std::optional<std::string> JsonUtils::GetString(const Json& object, std::string_view key)
	{
		const Json* value = Find(object, key);
		if (!value || !value->is_string())
			return std::nullopt;
		return value->get<std::string>();
	}

	std::optional<int64_t> JsonUtils::GetInteger(const Json& object, std::string_view key)
	{
		const Json* value = Find(object, key);
		if (!value)
			return std::nullopt;
		if (value->is_number_unsigned())
		{
			if (value->get<uint64_t>() > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
				return std::nullopt;
			return static_cast<int64_t>(value->get<uint64_t>());
		}
		if (value->is_number_integer())
			return value->get<int64_t>();
		if (value->is_number_float())
		{
			const double number = value->get<double>();
			if (std::isfinite(number) && std::floor(number) == number && std::abs(number) < 9.0e15)
				return static_cast<int64_t>(number);
		}
		return std::nullopt;
	}

	std::optional<double> JsonUtils::GetNumber(const Json& object, std::string_view key)
	{
		const Json* value = Find(object, key);
		if (!value || !value->is_number())
			return std::nullopt;
		return value->get<double>();
	}

	std::optional<bool> JsonUtils::GetBool(const Json& object, std::string_view key)
	{
		const Json* value = Find(object, key);
		if (!value || !value->is_boolean())
			return std::nullopt;
		return value->get<bool>();
	}

	void JsonUtils::MergePatch(Json& target, const Json& patch)
	{
		if (!patch.is_object())
		{
			target = patch;
			return;
		}
		if (!target.is_object())
			target = Json::object();
		for (const auto& [key, value] : patch.items())
		{
			if (value.is_null())
				target.erase(key);
			else
				MergePatch(target[key], value);
		}
	}

	std::string JsonUtils::EscapePointerToken(std::string_view token)
	{
		std::string escaped;
		escaped.reserve(token.size());
		for (char character : token)
		{
			if (character == '~')
				escaped += "~0";
			else if (character == '/')
				escaped += "~1";
			else
				escaped.push_back(character);
		}
		return escaped;
	}

	std::string Base64::Encode(std::string_view bytes)
	{
		std::string encoded;
		encoded.reserve((bytes.size() + 2) / 3 * 4);
		size_t i = 0;
		for (; i + 3 <= bytes.size(); i += 3)
		{
			const uint32_t triple = (static_cast<uint8_t>(bytes[i]) << 16) | (static_cast<uint8_t>(bytes[i + 1]) << 8) | static_cast<uint8_t>(bytes[i + 2]);
			encoded.push_back(Base64Alphabet[(triple >> 18) & 63]);
			encoded.push_back(Base64Alphabet[(triple >> 12) & 63]);
			encoded.push_back(Base64Alphabet[(triple >> 6) & 63]);
			encoded.push_back(Base64Alphabet[triple & 63]);
		}
		const size_t remaining = bytes.size() - i;
		if (remaining > 0)
		{
			uint32_t triple = static_cast<uint8_t>(bytes[i]) << 16;
			if (remaining == 2)
				triple |= static_cast<uint8_t>(bytes[i + 1]) << 8;
			encoded.push_back(Base64Alphabet[(triple >> 18) & 63]);
			encoded.push_back(Base64Alphabet[(triple >> 12) & 63]);
			encoded.push_back(remaining == 2 ? Base64Alphabet[(triple >> 6) & 63] : '=');
			encoded.push_back('=');
		}
		return encoded;
	}

	Result<std::string> Base64::Decode(std::string_view text)
	{
		if (text.size() % 4 != 0)
			return Error("the base64 text has {} characters, not a multiple of 4", text.size());
		std::string decoded;
		decoded.reserve(text.size() / 4 * 3);
		for (size_t i = 0; i < text.size(); i += 4)
		{
			const bool last = i + 4 == text.size();
			std::array<int, 4> values{};
			int padding = 0;
			for (size_t j = 0; j < 4; j++)
			{
				const char character = text[i + j];
				if (character == '=' && last && j >= 2)
				{
					padding++;
					values[j] = 0;
					continue;
				}
				if (padding > 0)
					return Error("misplaced '=' padding at offset {}", i + j);
				values[j] = Base64Value(character);
				if (values[j] < 0)
					return Error("invalid base64 character at offset {}", i + j);
			}
			const uint32_t triple = (static_cast<uint32_t>(values[0]) << 18) | (static_cast<uint32_t>(values[1]) << 12) | (static_cast<uint32_t>(values[2]) << 6) | static_cast<uint32_t>(values[3]);
			decoded.push_back(static_cast<char>((triple >> 16) & 0xFF));
			if (padding < 2)
				decoded.push_back(static_cast<char>((triple >> 8) & 0xFF));
			if (padding < 1)
				decoded.push_back(static_cast<char>(triple & 0xFF));
		}
		return decoded;
	}

	size_t Suggestions::Distance(std::string_view left, std::string_view right)
	{
		// Optimal string alignment distance (Damerau-Levenshtein with adjacent transpositions),
		// ASCII case-insensitive.
		const size_t rows = left.size() + 1;
		const size_t columns = right.size() + 1;
		std::vector<size_t> distance(rows * columns, 0);
		auto at = [&](size_t row, size_t column) -> size_t& { return distance[row * columns + column]; };
		for (size_t row = 0; row < rows; row++)
			at(row, 0) = row;
		for (size_t column = 0; column < columns; column++)
			at(0, column) = column;
		for (size_t row = 1; row < rows; row++)
		{
			for (size_t column = 1; column < columns; column++)
			{
				const char a = StringUtils::ToLowerASCII(left[row - 1]);
				const char b = StringUtils::ToLowerASCII(right[column - 1]);
				const size_t cost = a == b ? 0 : 1;
				size_t best = std::min({ at(row - 1, column) + 1, at(row, column - 1) + 1, at(row - 1, column - 1) + cost });
				if (row > 1 && column > 1 && a == StringUtils::ToLowerASCII(right[column - 2]) && StringUtils::ToLowerASCII(left[row - 2]) == b)
					best = std::min(best, at(row - 2, column - 2) + 1);
				at(row, column) = best;
			}
		}
		return at(rows - 1, columns - 1);
	}

	std::vector<std::string> Suggestions::Find(std::string_view input, const std::vector<std::string>& candidates, size_t maxCount, size_t maxDistance)
	{
		auto toLower = [](std::string_view text) {
			std::string lower(text);
			for (char& character : lower)
				character = StringUtils::ToLowerASCII(character);
			return lower;
		};
		const std::string lowerInput = toLower(input);

		std::vector<std::pair<size_t, std::string>> ranked;
		for (const std::string& candidate : candidates)
		{
			// Long inputs (paths, sentences) are not compared character by character.
			if (candidate.size() > 256 || input.size() > 256)
				continue;
			const size_t distance = Distance(input, candidate);
			const bool contains = !lowerInput.empty() && toLower(candidate).find(lowerInput) != std::string::npos;
			if (distance <= maxDistance || contains)
				ranked.emplace_back(contains ? std::min(distance, maxDistance) : distance, candidate);
		}
		std::stable_sort(ranked.begin(), ranked.end(), [](const auto& left, const auto& right) { return left.first < right.first; });

		std::vector<std::string> result;
		for (auto& [distance, candidate] : ranked)
		{
			if (result.size() >= maxCount)
				break;
			if (std::find(result.begin(), result.end(), candidate) == result.end())
				result.push_back(std::move(candidate));
		}
		return result;
	}

	std::string Suggestions::Join(const std::vector<std::string>& names)
	{
		std::string text;
		for (size_t i = 0; i < names.size(); i++)
		{
			if (i > 0)
				text += i + 1 == names.size() ? " or " : ", ";
			text += "'" + names[i] + "'";
		}
		return text;
	}

	std::string FormatUtcTimestamp()
	{
		return FormatUtcTimestamp(std::chrono::system_clock::now());
	}

	std::string FormatUtcTimestamp(std::chrono::system_clock::time_point now)
	{
		// Calendar arithmetic instead of gmtime(), which is not thread-safe.
		const auto days = std::chrono::floor<std::chrono::days>(now);
		const std::chrono::year_month_day date(days);
		const std::chrono::hh_mm_ss time(std::chrono::floor<std::chrono::milliseconds>(now - days));
		return fmt::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}Z", static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
			time.hours().count(), time.minutes().count(), time.seconds().count(), time.subseconds().count());
	}

}
