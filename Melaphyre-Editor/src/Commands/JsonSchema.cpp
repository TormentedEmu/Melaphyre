#include "JsonSchema.h"

#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Core/Log.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>

namespace Melaphyre {

	namespace {

		constexpr std::string_view DefinitionPrefix = "#/$defs/";

		std::map<std::string, Json, std::less<>>& GetDefinitionTable()
		{
			static std::map<std::string, Json, std::less<>> s_Definitions;
			return s_Definitions;
		}

		std::mutex& GetDefinitionMutex()
		{
			static std::mutex s_Mutex;
			return s_Mutex;
		}

		std::string_view TypeName(const Json& value)
		{
			switch (value.type())
			{
				case Json::value_t::null: return "null";
				case Json::value_t::boolean: return "boolean";
				case Json::value_t::number_integer:
				case Json::value_t::number_unsigned: return "integer";
				case Json::value_t::number_float: return "number";
				case Json::value_t::string: return "string";
				case Json::value_t::array: return "array";
				case Json::value_t::object: return "object";
				default: return "unsupported value";
			}
		}

		bool MatchesType(const Json& value, std::string_view type)
		{
			if (type == "null")
				return value.is_null();
			if (type == "boolean")
				return value.is_boolean();
			if (type == "integer")
			{
				if (value.is_number_integer())
					return true;
				if (!value.is_number_float())
					return false;
				// Whole numbers beyond 2^53 are not exact as doubles and cannot become int64 safely.
				const double number = value.get<double>();
				return std::isfinite(number) && std::floor(number) == number && std::fabs(number) <= 9007199254740992.0;
			}
			if (type == "number")
				return value.is_number();
			if (type == "string")
				return value.is_string();
			if (type == "array")
				return value.is_array();
			if (type == "object")
				return value.is_object();
			return false;
		}

		size_t CountCodePoints(std::string_view text)
		{
			size_t count = 0;
			for (char character : text)
			{
				if ((static_cast<unsigned char>(character) & 0xC0) != 0x80)
					count++;
			}
			return count;
		}

		std::string DescribeValue(const Json& value)
		{
			std::string text = JsonUtils::Dump(value);
			if (text.size() > 60)
			{
				// Cut on a character boundary, not inside a UTF-8 sequence.
				size_t cut = 57;
				while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
					cut--;
				text = text.substr(0, cut) + "...";
			}
			return text;
		}

		std::string FormatLimit(double value)
		{
			// Integer bounds read as integers ("10", not "10.0").
			if (std::floor(value) == value && std::fabs(value) <= 9007199254740992.0)
				return fmt::format("{}", static_cast<int64_t>(value));
			return JsonUtils::Dump(JsonUtils::Number(value));
		}

		// A non-negative integer keyword (minLength, maxItems, ...), signed or unsigned in the JSON.
		std::optional<uint64_t> CountKeyword(const Json& schema, const char* key)
		{
			const auto found = schema.find(key);
			if (found == schema.end() || !found->is_number_integer())
				return std::nullopt;
			if (found->is_number_unsigned())
				return found->get<uint64_t>();
			const int64_t number = found->get<int64_t>();
			return number < 0 ? std::nullopt : std::optional<uint64_t>(static_cast<uint64_t>(number));
		}

		const Json* ResolveReference(const Json& schema)
		{
			const auto reference = schema.find("$ref");
			if (reference == schema.end() || !reference->is_string())
				return nullptr;
			const std::string& text = reference->get_ref<const std::string&>();
			if (text.rfind(DefinitionPrefix, 0) != 0)
				return nullptr;
			return SchemaDefinitions::Find(std::string_view(text).substr(DefinitionPrefix.size()));
		}

		class Validation
		{
		public:
			explicit Validation(size_t maxViolations)
				: m_MaxViolations(maxViolations)
			{
			}

			bool IsFull() const { return m_Violations.size() >= m_MaxViolations; }
			std::vector<SchemaViolation> TakeViolations() { return std::move(m_Violations); }

			void Add(const std::string& pointer, std::string message)
			{
				if (!IsFull())
					m_Violations.push_back({ pointer, std::move(message) });
			}

			void Validate(const Json& schema, const Json& value, const std::string& pointer, uint32_t depth)
			{
				if (IsFull())
					return;
				if (depth > JsonUtils::MaxDepth)
				{
					Add(pointer, "the value is nested too deeply");
					return;
				}
				if (!schema.is_object())
					return;

				if (schema.contains("$ref"))
				{
					const Json* definition = ResolveReference(schema);
					if (!definition)
					{
						// A schema bug, reported instead of accepting anything.
						Add(pointer, fmt::format("the schema refers to an unknown definition {}", JsonUtils::Dump(schema["$ref"])));
						return;
					}
					Validate(*definition, value, pointer, depth + 1);
					return;
				}

				if (const auto anyOf = schema.find("anyOf"); anyOf != schema.end() && anyOf->is_array())
				{
					std::vector<std::string> alternatives;
					for (const Json& alternative : *anyOf)
					{
						Validation attempt(1);
						attempt.Validate(alternative, value, pointer, depth + 1);
						if (attempt.m_Violations.empty())
							return;
						alternatives.push_back(attempt.m_Violations.front().Message);
					}
					std::string message = "does not match any allowed form";
					for (const std::string& alternative : alternatives)
						message += "; " + alternative;
					Add(pointer, message);
					return;
				}

				if (const auto type = schema.find("type"); type != schema.end())
				{
					bool matches = false;
					std::string expected;
					if (type->is_string())
					{
						expected = type->get<std::string>();
						matches = MatchesType(value, expected);
					}
					else if (type->is_array())
					{
						for (const Json& candidate : *type)
						{
							if (!candidate.is_string())
								continue;
							if (!expected.empty())
								expected += " or ";
							expected += candidate.get<std::string>();
							matches = matches || MatchesType(value, candidate.get<std::string>());
						}
					}
					if (!matches)
					{
						Add(pointer, fmt::format("expected {}, got {}", expected, TypeName(value)));
						return;
					}
				}

				if (const auto values = schema.find("enum"); values != schema.end() && values->is_array())
				{
					if (std::find(values->begin(), values->end(), value) == values->end())
					{
						std::vector<std::string> names;
						for (const Json& candidate : *values)
							names.push_back(candidate.is_string() ? candidate.get<std::string>() : JsonUtils::Dump(candidate));
						std::string message = fmt::format("{} is not one of {}", DescribeValue(value), Suggestions::Join(names));
						if (value.is_string())
						{
							const std::vector<std::string> close = Suggestions::Find(value.get<std::string>(), names, 1);
							if (!close.empty())
								message += fmt::format(" (did you mean '{}'?)", close.front());
						}
						Add(pointer, message);
						return;
					}
				}
				if (const auto constant = schema.find("const"); constant != schema.end() && *constant != value)
				{
					Add(pointer, fmt::format("expected {}", DescribeValue(*constant)));
					return;
				}

				if (value.is_string())
				{
					const size_t length = CountCodePoints(value.get_ref<const std::string&>());
					if (const std::optional<uint64_t> minimum = CountKeyword(schema, "minLength"); minimum && length < *minimum)
						Add(pointer, *minimum == 1 ? std::string("must not be empty") : fmt::format("must be at least {} characters long", *minimum));
					if (const std::optional<uint64_t> maximum = CountKeyword(schema, "maxLength"); maximum && length > *maximum)
						Add(pointer, fmt::format("must be at most {} characters long (got {})", *maximum, length));
				}
				else if (value.is_number())
				{
					const double number = value.get<double>();
					if (const auto minimum = schema.find("minimum"); minimum != schema.end() && minimum->is_number() && number < minimum->get<double>())
						Add(pointer, fmt::format("{} is below the minimum {}", DescribeValue(value), FormatLimit(minimum->get<double>())));
					if (const auto maximum = schema.find("maximum"); maximum != schema.end() && maximum->is_number() && number > maximum->get<double>())
						Add(pointer, fmt::format("{} is above the maximum {}", DescribeValue(value), FormatLimit(maximum->get<double>())));
				}
				else if (value.is_array())
				{
					if (const std::optional<uint64_t> minimum = CountKeyword(schema, "minItems"); minimum && value.size() < *minimum)
						Add(pointer, fmt::format("expected at least {} item(s), got {}", *minimum, value.size()));
					if (const std::optional<uint64_t> maximum = CountKeyword(schema, "maxItems"); maximum && value.size() > *maximum)
					{
						// Too many items: not worth validating each of a huge array.
						Add(pointer, fmt::format("expected at most {} item(s), got {}", *maximum, value.size()));
						return;
					}
					if (const auto items = schema.find("items"); items != schema.end())
					{
						for (size_t i = 0; i < value.size() && !IsFull(); i++)
							Validate(*items, value[i], pointer + "/" + std::to_string(i), depth + 1);
					}
				}
				else if (value.is_object())
					ValidateObject(schema, value, pointer, depth);
			}
		private:
			void ValidateObject(const Json& schema, const Json& value, const std::string& pointer, uint32_t depth)
			{
				const auto properties = schema.find("properties");
				const bool hasProperties = properties != schema.end() && properties->is_object();

				if (const auto required = schema.find("required"); required != schema.end() && required->is_array())
				{
					for (const Json& name : *required)
					{
						if (name.is_string() && !value.contains(name.get<std::string>()))
							Add(pointer, fmt::format("missing required property '{}'", name.get<std::string>()));
					}
				}
				if (const std::optional<uint64_t> minimum = CountKeyword(schema, "minProperties"); minimum && value.size() < *minimum)
					Add(pointer, fmt::format("expected at least {} propert{}", *minimum, *minimum == 1 ? "y" : "ies"));

				const auto additional = schema.find("additionalProperties");
				std::vector<std::string> known;
				if (hasProperties)
				{
					for (const auto& [name, propertySchema] : properties->items())
						known.push_back(name);
				}

				for (const auto& [name, propertyValue] : value.items())
				{
					if (IsFull())
						return;
					const std::string propertyPointer = pointer + "/" + JsonUtils::EscapePointerToken(name);
					if (hasProperties)
					{
						if (const auto property = properties->find(name); property != properties->end())
						{
							Validate(*property, propertyValue, propertyPointer, depth + 1);
							continue;
						}
					}
					if (additional == schema.end())
						continue;
					if (additional->is_boolean() && !additional->get<bool>())
					{
						std::string message = fmt::format("unknown property '{}'", name);
						const std::vector<std::string> close = Suggestions::Find(name, known, 1);
						if (!close.empty())
							message += fmt::format(" (did you mean '{}'?)", close.front());
						else if (!known.empty())
							message += fmt::format(" (allowed: {})", Suggestions::Join(known));
						Add(propertyPointer, message);
					}
					else if (additional->is_object())
						Validate(*additional, propertyValue, propertyPointer, depth + 1);
				}
			}
		private:
			size_t m_MaxViolations;
			std::vector<SchemaViolation> m_Violations;
		};

		Json Inline(const Json& schema, uint32_t depth)
		{
			// A recursive definition cannot be inlined: stop (also in builds without asserts).
			if (depth >= 256)
			{
				MP_CORE_ERROR("Schema references nest too deeply (recursive definition?)");
				return Json::object();
			}
			if (schema.is_array())
			{
				Json result = Json::array();
				for (const Json& element : schema)
					result.push_back(Inline(element, depth + 1));
				return result;
			}
			if (!schema.is_object())
				return schema;

			if (const Json* definition = ResolveReference(schema))
			{
				Json result = Inline(*definition, depth + 1);
				// Annotations next to the reference (a property's own description) win.
				for (const auto& [key, value] : schema.items())
				{
					if (key != "$ref")
						result[key] = Inline(value, depth + 1);
				}
				return result;
			}

			Json result = Json::object();
			for (const auto& [key, value] : schema.items())
				result[key] = Inline(value, depth + 1);
			return result;
		}

		void CheckKeywords(const Json& schema, const std::string& location, std::vector<std::string>& problems)
		{
			static const std::vector<std::string_view> s_Keywords = { "type", "properties", "required", "additionalProperties", "items", "minItems", "maxItems",
				"minProperties", "enum", "const", "minimum", "maximum", "minLength", "maxLength", "anyOf", "$ref", "title", "description", "default", "examples",
				"deprecated", "contentEncoding", "contentMediaType" };
			if (!schema.is_object())
			{
				problems.push_back(fmt::format("{}: a schema must be an object", location));
				return;
			}
			for (const auto& [key, value] : schema.items())
			{
				if (std::find(s_Keywords.begin(), s_Keywords.end(), key) == s_Keywords.end())
				{
					problems.push_back(fmt::format("{}: unsupported keyword '{}'", location, key));
					continue;
				}
				if (key == "properties")
				{
					for (const auto& [name, property] : value.items())
						CheckKeywords(property, location + "/properties/" + name, problems);
				}
				else if ((key == "items" || key == "additionalProperties") && value.is_object())
					CheckKeywords(value, location + "/" + key, problems);
				else if (key == "anyOf")
				{
					if (!value.is_array())
						problems.push_back(fmt::format("{}/anyOf: must be an array", location));
					else
					{
						for (size_t i = 0; i < value.size(); i++)
							CheckKeywords(value[i], fmt::format("{}/anyOf/{}", location, i), problems);
					}
				}
				else if ((key == "minLength" || key == "maxLength" || key == "minItems" || key == "maxItems" || key == "minProperties") && (!value.is_number_integer() || (value.is_number_integer() && !value.is_number_unsigned() && value.get<int64_t>() < 0)))
					problems.push_back(fmt::format("{}/{}: must be a non-negative integer", location, key));
				else if ((key == "minimum" || key == "maximum") && !value.is_number())
					problems.push_back(fmt::format("{}/{}: must be a number", location, key));
				else if (key == "$ref" && !ResolveReference(schema))
					problems.push_back(fmt::format("{}: unknown reference {}", location, JsonUtils::Dump(value)));
			}
		}

	}

	Schema Schema::Object()
	{
		Json json = Json::object();
		json["type"] = "object";
		json["properties"] = Json::object();
		json["additionalProperties"] = false;
		return Schema(std::move(json));
	}

	Schema Schema::String()
	{
		return Schema(Json{ { "type", "string" } });
	}

	Schema Schema::Integer()
	{
		return Schema(Json{ { "type", "integer" } });
	}

	Schema Schema::Number()
	{
		return Schema(Json{ { "type", "number" } });
	}

	Schema Schema::Boolean()
	{
		return Schema(Json{ { "type", "boolean" } });
	}

	Schema Schema::Array(const Schema& items)
	{
		Json json = Json::object();
		json["type"] = "array";
		json["items"] = items.ToJson();
		return Schema(std::move(json));
	}

	Schema Schema::Enum(std::initializer_list<std::string_view> values)
	{
		Json list = Json::array();
		for (std::string_view value : values)
			list.push_back(std::string(value));
		Json json = Json::object();
		json["type"] = "string";
		json["enum"] = std::move(list);
		return Schema(std::move(json));
	}

	Schema Schema::Enum(const std::vector<std::string>& values)
	{
		Json json = Json::object();
		json["type"] = "string";
		json["enum"] = values;
		return Schema(std::move(json));
	}

	Schema Schema::Ref(std::string_view definition)
	{
		MP_CORE_ASSERT(SchemaDefinitions::Find(definition), "Unknown schema definition '{}'", definition);
		return Schema(Json{ { "$ref", std::string(DefinitionPrefix) + std::string(definition) } });
	}

	Schema Schema::Any()
	{
		return Schema(Json::object());
	}

	Schema Schema::Map(const Schema& values)
	{
		Json json = Json::object();
		json["type"] = "object";
		json["additionalProperties"] = values.ToJson();
		return Schema(std::move(json));
	}

	Schema Schema::AnyOf(std::initializer_list<Schema> alternatives)
	{
		Json list = Json::array();
		for (const Schema& alternative : alternatives)
			list.push_back(alternative.ToJson());
		return Schema(Json{ { "anyOf", std::move(list) } });
	}

	Schema& Schema::Title(std::string_view title)
	{
		m_Json["title"] = std::string(title);
		return *this;
	}

	Schema& Schema::Description(std::string_view description)
	{
		m_Json["description"] = std::string(description);
		return *this;
	}

	Schema& Schema::Default(Json value)
	{
		m_Json["default"] = std::move(value);
		return *this;
	}

	Schema& Schema::Minimum(double minimum)
	{
		m_Json["minimum"] = JsonUtils::Number(minimum);
		if (std::floor(minimum) == minimum && std::abs(minimum) < 9.0e15)
			m_Json["minimum"] = static_cast<int64_t>(minimum);
		return *this;
	}

	Schema& Schema::Maximum(double maximum)
	{
		m_Json["maximum"] = JsonUtils::Number(maximum);
		if (std::floor(maximum) == maximum && std::abs(maximum) < 9.0e15)
			m_Json["maximum"] = static_cast<int64_t>(maximum);
		return *this;
	}

	Schema& Schema::Range(double minimum, double maximum)
	{
		return Minimum(minimum).Maximum(maximum);
	}

	Schema& Schema::MinLength(uint64_t length)
	{
		m_Json["minLength"] = length;
		return *this;
	}

	Schema& Schema::MaxLength(uint64_t length)
	{
		m_Json["maxLength"] = length;
		return *this;
	}

	Schema& Schema::MinItems(uint64_t count)
	{
		m_Json["minItems"] = count;
		return *this;
	}

	Schema& Schema::MaxItems(uint64_t count)
	{
		m_Json["maxItems"] = count;
		return *this;
	}

	Schema& Schema::MinProperties(uint64_t count)
	{
		m_Json["minProperties"] = count;
		return *this;
	}

	Schema& Schema::Nullable()
	{
		if (m_Json.contains("$ref") || !m_Json.contains("type"))
		{
			// A reference (or an untyped schema) becomes "anyOf: [schema, null]".
			Json alternatives = Json::array();
			alternatives.push_back(m_Json);
			alternatives.push_back(Json{ { "type", "null" } });
			Json json = Json::object();
			json["anyOf"] = std::move(alternatives);
			m_Json = std::move(json);
			return *this;
		}
		Json& type = m_Json["type"];
		if (type.is_string())
			type = Json::array({ type.get<std::string>(), "null" });
		if (m_Json.contains("enum"))
			m_Json["enum"].push_back(nullptr);
		return *this;
	}

	Schema& Schema::Property(std::string_view name, const Schema& schema)
	{
		MP_CORE_ASSERT(m_Json.contains("properties"), "Property() on a schema that is not an Object()");
		MP_CORE_ASSERT(!m_Json["properties"].contains(name), "Duplicate schema property '{}'", name);
		m_Json["properties"][std::string(name)] = schema.ToJson();
		return *this;
	}

	Schema& Schema::Required(std::string_view name, const Schema& schema)
	{
		Property(name, schema);
		if (!m_Json.contains("required"))
		{
			// "required" goes right after "properties" so the emitted schema reads naturally.
			Json reordered = Json::object();
			for (const auto& [key, value] : m_Json.items())
			{
				reordered[key] = value;
				if (key == "properties")
					reordered["required"] = Json::array();
			}
			m_Json = std::move(reordered);
		}
		m_Json["required"].push_back(std::string(name));
		return *this;
	}

	Schema& Schema::AnyProperties()
	{
		m_Json.erase("additionalProperties");
		if (m_Json.contains("properties") && m_Json["properties"].empty())
			m_Json.erase("properties");
		return *this;
	}

	Schema& Schema::ContentEncoding(std::string_view encoding)
	{
		m_Json["contentEncoding"] = std::string(encoding);
		return *this;
	}

	Schema& Schema::ContentMediaType(std::string_view mediaType)
	{
		m_Json["contentMediaType"] = std::string(mediaType);
		return *this;
	}

	const Json& Schema::GetPropertyDefault(std::string_view property) const
	{
		static const Json s_Null;
		const auto properties = m_Json.find("properties");
		if (properties == m_Json.end())
			return s_Null;
		const auto entry = properties->find(property);
		if (entry == properties->end())
			return s_Null;
		const auto value = entry->find("default");
		return value == entry->end() ? s_Null : *value;
	}

	bool Schema::HasProperty(std::string_view property) const
	{
		const auto properties = m_Json.find("properties");
		return properties != m_Json.end() && properties->contains(property);
	}

	void SchemaDefinitions::Register(std::string_view name, const Schema& schema)
	{
		std::scoped_lock lock(GetDefinitionMutex());
		GetDefinitionTable()[std::string(name)] = schema.ToJson();
	}

	const Json* SchemaDefinitions::Find(std::string_view name)
	{
		std::scoped_lock lock(GetDefinitionMutex());
		auto& table = GetDefinitionTable();
		const auto it = table.find(name);
		// Entries are never removed, and std::map nodes are stable.
		return it == table.end() ? nullptr : &it->second;
	}

	Json SchemaDefinitions::GetAll()
	{
		std::scoped_lock lock(GetDefinitionMutex());
		Json all = Json::object();
		for (const auto& [name, schema] : GetDefinitionTable())
			all[name] = schema;
		return all;
	}

	std::vector<SchemaViolation> SchemaValidator::Validate(const Json& schema, const Json& value, size_t maxViolations)
	{
		Validation validation(std::max<size_t>(1, maxViolations));
		validation.Validate(schema, value, std::string(), 0);
		return validation.TakeViolations();
	}

	Json SchemaValidator::InlineReferences(const Json& schema)
	{
		return Inline(schema, 0);
	}

	std::vector<std::string> SchemaValidator::CheckSubset(const Json& schema)
	{
		std::vector<std::string> problems;
		CheckKeywords(schema, "#", problems);
		return problems;
	}

}
