#include "mppch.h"
#include "ValueSerialization.h"

#include "Melaphyre/Math/Math.h"

#include <fast_float/fast_float.h>
#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>

#include <charconv>
#include <cmath>

namespace Melaphyre {

	namespace {

		// Untrusted documents may be deeply nested or use YAML aliases to build cycles and
		// exponential expansions; readers stop at these limits instead of exhausting the stack.
		constexpr uint32_t MaxNestingDepth = 64;
		constexpr size_t MaxElementCount = 1'000'000;

		bool IsStorableAsFloat(double value)
		{
			return std::isfinite(value) && std::abs(value) <= static_cast<double>(std::numeric_limits<float>::max());
		}

		bool IsIntegerText(std::string_view text)
		{
			if (text.empty())
				return false;
			size_t start = (text[0] == '-' || text[0] == '+') ? 1 : 0;
			if (start == text.size())
				return false;
			for (size_t i = start; i < text.size(); i++)
			{
				if (text[i] < '0' || text[i] > '9')
					return false;
			}
			return true;
		}

		// Floating-point text by the std::from_chars rules (no leading '+' or spaces, no hexadecimal, never
		// the user's locale), all of it or nothing. Through fast_float: Apple's libc++ has no floating-point
		// std::from_chars before macOS 26, and the engine targets macOS 13.
		bool ParseWholeDouble(std::string_view text, double& value)
		{
			const auto [end, error] = fast_float::from_chars(text.data(), text.data() + text.size(), value);
			return error == std::errc() && end == text.data() + text.size();
		}

		bool IsFloatText(std::string_view text)
		{
			if (text == ".nan" || text == ".NaN" || text == ".inf" || text == "-.inf" || text == "+.inf" || text == ".Inf" || text == "-.Inf")
				return true;
			double value = 0.0;
			return ParseWholeDouble(text, value);
		}

		// Text that a YAML reader would not take as a string when written unquoted.
		bool NeedsQuotes(std::string_view text)
		{
			if (text.empty() || IsIntegerText(text) || IsFloatText(text))
				return true;
			static constexpr std::string_view s_Keywords[] = { "true", "false", "True", "False", "TRUE", "FALSE", "yes", "no", "Yes", "No", "YES", "NO", "on", "off", "On", "Off", "ON", "OFF", "null", "Null", "NULL", "~", "y", "n", "Y", "N" };
			for (std::string_view keyword : s_Keywords)
			{
				if (text == keyword)
					return true;
			}
			return text.front() == ' ' || text.back() == ' ';
		}

		std::string FormatYamlNumber(double value)
		{
			if (std::isnan(value))
				return ".nan";
			if (std::isinf(value))
				return value > 0.0 ? ".inf" : "-.inf";
			return FormatNumber(value);
		}

		void WriteNumbers(YAML::Emitter& out, std::initializer_list<float> values)
		{
			out << YAML::Flow << YAML::BeginSeq;
			for (float value : values)
				out << FormatYamlNumber(value);
			out << YAML::EndSeq;
		}

		bool IsScalarValue(const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::Array:
				case ValueType::Map: return false;
				default: return true;
			}
		}

		void Warn(const ValueReadContext& context, std::string message)
		{
			if (context.Warnings)
				context.Warnings->push_back(std::move(message));
		}

		std::string Describe(const YAML::Node& node)
		{
			if (!node.IsDefined() || node.IsNull())
				return "nothing";
			if (node.IsScalar())
				return fmt::format("'{}'", node.Scalar());
			if (node.IsSequence())
				return fmt::format("a sequence of {}", node.size());
			return "a map";
		}

		Result<double> ReadYamlNumber(const YAML::Node& node)
		{
			if (!node.IsScalar())
				return Error("expected a number, got {}", Describe(node));
			const std::string& text = node.Scalar();
			if (text == ".nan" || text == ".NaN")
				return std::numeric_limits<double>::quiet_NaN();
			if (text == ".inf" || text == "+.inf" || text == ".Inf")
				return std::numeric_limits<double>::infinity();
			if (text == "-.inf" || text == "-.Inf")
				return -std::numeric_limits<double>::infinity();
			double value = 0.0;
			if (!ParseWholeDouble(text, value))
				return Error("expected a number, got '{}'", text);
			return value;
		}

		template<int N>
		Result<glm::vec<N, float>> ReadYamlVector(const YAML::Node& node)
		{
			if (!node.IsSequence() || node.size() != N)
				return Error("expected a sequence of {} numbers, got {}", N, Describe(node));
			glm::vec<N, float> result(0.0f);
			for (int i = 0; i < N; i++)
			{
				Result<double> component = ReadYamlNumber(node[i]);
				if (component.IsError())
					return Error("element {}: {}", i, component.GetError());
				if (!IsStorableAsFloat(*component))
					return Error("element {}: {} is not a finite number", i, node[i].Scalar());
				result[i] = static_cast<float>(*component);
			}
			return result;
		}

		Result<uint64_t> ParseID(std::string_view text)
		{
			uint64_t value = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			if (text.empty() || error != std::errc() || end != text.data() + text.size())
				return Error("'{}' is not an ID", text);
			return value;
		}

		Result<Value> ReadEnum(std::string_view text, const ValueReadContext& context)
		{
			if (IsIntegerText(text))
			{
				int64_t index = 0;
				const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), index);
				if (error != std::errc() || end != text.data() + text.size())
					return Error("'{}' is not a valid enum index", text);
				return Value::Enum(index);
			}
			if (context.EnumNames)
			{
				for (size_t i = 0; i < context.EnumNames->size(); i++)
				{
					if ((*context.EnumNames)[i] == text)
						return Value::Enum(static_cast<int64_t>(i));
				}
				return Error("'{}' is not one of: {}", text, fmt::join(*context.EnumNames, ", "));
			}
			return Error("'{}' is not an enum index", text);
		}

		Result<Value> ResolveAsset(std::string_view text, const ValueReadContext& context)
		{
			if (Result<uint64_t> handle = ParseID(text); handle.IsOk())
				return Value::Asset(*handle, context.AssetFilter);
			if (context.Resolver)
			{
				if (std::optional<AssetHandle> handle = context.Resolver->Resolve(text, context.AssetFilter))
					return Value::Asset(*handle, context.AssetFilter);
			}
			Warn(context, fmt::format("asset '{}' could not be resolved; the reference was cleared", text));
			return Value::Asset(0, context.AssetFilter);
		}

		Result<Value> InferScalar(const YAML::Node& node, const ValueReadContext& context)
		{
			const std::string& text = node.Scalar();
			// A quoted scalar carries the non-specific tag "!": always a string. "!entity" and "!asset"
			// mark references written without a schema (see WriteValue).
			if (node.Tag() == "!")
				return Value::String(text);
			if (node.Tag() == "!entity" || node.Tag() == "!asset")
			{
				Result<uint64_t> id = ParseID(text);
				if (id.IsOk())
					return node.Tag() == "!entity" ? Value::Entity(*id) : Value::Asset(*id);
				// Hand-written files may name an asset by its reference text ("!asset Assets/Scripts/Player.lua").
				if (node.Tag() == "!asset" && context.Resolver)
				{
					ValueReadContext assetContext = context;
					assetContext.AssetFilter = AssetType::None;
					return ResolveAsset(text, assetContext);
				}
				return Value::String(text);
			}
			if (IsIntegerText(text))
			{
				int64_t integer = 0;
				const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), integer);
				if (error == std::errc() && end == text.data() + text.size())
					return Value::Int(integer);
				// Integers beyond the int64 range can only be 64-bit IDs (entities or assets).
				uint64_t unsignedInteger = 0;
				const auto [unsignedEnd, unsignedError] = std::from_chars(text.data(), text.data() + text.size(), unsignedInteger);
				if (unsignedError == std::errc() && unsignedEnd == text.data() + text.size())
					return Value::Entity(UUID(unsignedInteger));
			}
			if (IsFloatText(text))
				return Value::Float(*ReadYamlNumber(node));
			if (text == "true" || text == "True" || text == "TRUE")
				return Value::Bool(true);
			if (text == "false" || text == "False" || text == "FALSE")
				return Value::Bool(false);
			return Value::String(text);
		}

	}

	std::string FormatNumber(double value)
	{
		if (!std::isfinite(value))
			return fmt::format("{}", value);
		const float asFloat = static_cast<float>(value);
		if (static_cast<double>(asFloat) == value)
			return fmt::format("{}", asFloat);
		return fmt::format("{}", value);
	}

	ValueReadContext ValueReadContext::ForField(const FieldInfo& field, const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings)
	{
		ValueReadContext context;
		context.ExpectedType = field.Type;
		context.ElementType = field.ElementType;
		context.AssetFilter = field.AssetFilter;
		context.EnumNames = field.EnumNames.empty() ? nullptr : &field.EnumNames;
		context.Resolver = resolver;
		context.Warnings = warnings;
		return context;
	}

	ValueWriteContext ValueWriteContext::ForField(const FieldInfo& field)
	{
		ValueWriteContext context;
		context.EnumNames = field.EnumNames.empty() ? nullptr : &field.EnumNames;
		context.ElementType = field.ElementType;
		return context;
	}

	void WriteValue(YAML::Emitter& out, const Value& value, const ValueWriteContext& context)
	{
		switch (value.GetType())
		{
			case ValueType::None: out << YAML::Null; break;
			case ValueType::Bool: out << (value.GetBool() ? "true" : "false"); break;
			case ValueType::Int: out << value.GetInt(); break;
			case ValueType::Float:
			{
				std::string text = FormatYamlNumber(value.GetFloat());
				// Without a schema the reader infers types: make whole numbers read back as floats.
				if (context.Untyped && text.find_first_of(".eEni") == std::string::npos)
					text += ".0";
				out << text;
				break;
			}
			case ValueType::String:
				if (NeedsQuotes(value.GetString()))
					out << YAML::DoubleQuoted << value.GetString();
				else
					out << value.GetString();
				break;
			case ValueType::Vec2:
			{
				const glm::vec2 v = value.GetVec2();
				WriteNumbers(out, { v.x, v.y });
				break;
			}
			case ValueType::Vec3:
			case ValueType::Color3:
			{
				const glm::vec3 v = value.GetVec3();
				WriteNumbers(out, { v.x, v.y, v.z });
				break;
			}
			case ValueType::Vec4:
			case ValueType::Color4:
			{
				const glm::vec4 v = value.GetVec4();
				WriteNumbers(out, { v.x, v.y, v.z, v.w });
				break;
			}
			case ValueType::Quat:
			{
				const glm::vec3 euler = Math::QuatToEulerDegrees(value.GetQuat());
				WriteNumbers(out, { euler.x, euler.y, euler.z });
				break;
			}
			case ValueType::Enum:
			{
				const int64_t index = value.GetEnum();
				if (context.EnumNames && index >= 0 && index < static_cast<int64_t>(context.EnumNames->size()))
					out << (*context.EnumNames)[static_cast<size_t>(index)];
				else
					out << index;
				break;
			}
			case ValueType::Entity:
				if (context.Untyped)
					out << YAML::LocalTag("entity");
				out << static_cast<uint64_t>(value.GetEntity());
				break;
			case ValueType::Asset:
				if (context.Untyped)
					out << YAML::LocalTag("asset");
				out << static_cast<uint64_t>(value.GetAsset().Handle);
				break;
			case ValueType::Array:
			{
				const ValueArray& elements = value.GetArray();
				const bool flow = std::all_of(elements.begin(), elements.end(), IsScalarValue);
				if (flow)
					out << YAML::Flow;
				ValueWriteContext elementContext;
				elementContext.Untyped = context.Untyped || context.ElementType == ValueType::None;
				out << YAML::BeginSeq;
				for (const Value& element : elements)
					WriteValue(out, element, elementContext);
				out << YAML::EndSeq;
				break;
			}
			case ValueType::Map:
			{
				out << YAML::BeginMap;
				for (const auto& [key, element] : value.GetMap())
				{
					ValueWriteContext elementContext;
					elementContext.Untyped = true;
					out << YAML::Key << key << YAML::Value;
					WriteValue(out, element, elementContext);
				}
				out << YAML::EndMap;
				break;
			}
		}
	}

	namespace {

		Result<Value> ReadYaml(const YAML::Node& node, const ValueReadContext& context, uint32_t depth, size_t& budget);

	}

	Result<Value> ReadValue(const YAML::Node& node, const ValueReadContext& context)
	{
		size_t budget = MaxElementCount;
		try
		{
			return ReadYaml(node, context, 0, budget);
		}
		catch (const YAML::Exception& exception)
		{
			return Error("{}", exception.what());
		}
	}

	namespace {

		Result<Value> ReadYaml(const YAML::Node& node, const ValueReadContext& context, uint32_t depth, size_t& budget)
		{
			if (depth > MaxNestingDepth)
				return Error("the data is nested deeper than {} levels (or refers to itself)", MaxNestingDepth);
			if (budget == 0)
				return Error("the data has more than {} elements (an alias expansion?)", MaxElementCount);
			budget--;

			{
				switch (context.ExpectedType)
				{
					case ValueType::None:
					{
						if (!node.IsDefined() || node.IsNull())
							return Value();
						if (node.IsScalar())
							return InferScalar(node, context);
						ValueReadContext elementContext = context;
						elementContext.ExpectedType = ValueType::None;
						if (node.IsSequence())
						{
							ValueArray elements;
							for (const YAML::Node& element : node)
							{
								Result<Value> read = ReadYaml(element, elementContext, depth + 1, budget);
								if (read.IsError())
									return read;
								elements.push_back(std::move(*read));
							}
							return Value::Array(std::move(elements));
						}
						ValueMap entries;
						for (const auto& entry : node)
						{
							Result<Value> read = ReadYaml(entry.second, elementContext, depth + 1, budget);
							if (read.IsError())
								return Error("{}: {}", entry.first.Scalar(), read.GetError());
							entries.emplace_back(entry.first.Scalar(), std::move(*read));
						}
						return Value::Map(std::move(entries));
					}
					case ValueType::Bool:
					{
						if (!node.IsScalar())
							return Error("expected true or false, got {}", Describe(node));
						bool flag = false;
						if (!YAML::convert<bool>::decode(node, flag))
							return Error("expected true or false, got '{}'", node.Scalar());
						return Value::Bool(flag);
					}
					case ValueType::Int:
					{
						if (node.IsScalar() && IsIntegerText(node.Scalar()))
						{
							const std::string& text = node.Scalar();
							int64_t integer = 0;
							const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), integer);
							if (error != std::errc() || end != text.data() + text.size())
								return Error("{} is out of range", text);
							return Value::Int(integer);
						}
						Result<double> number = ReadYamlNumber(node);
						if (number.IsError())
							return Error(number.GetError());
						Result<int64_t> integer = Value::Float(*number).ToInt();
						if (integer.IsError())
							return Error(integer.GetError());
						return Value::Int(*integer);
					}
					case ValueType::Float:
					{
						Result<double> number = ReadYamlNumber(node);
						if (number.IsError())
							return Error(number.GetError());
						return Value::Float(*number);
					}
					case ValueType::String:
						if (!node.IsScalar())
							return Error("expected text, got {}", Describe(node));
						return Value::String(node.Scalar());
					case ValueType::Vec2:
					{
						Result<glm::vec2> v = ReadYamlVector<2>(node);
						return v.IsOk() ? Result<Value>(Value::Vec2(*v)) : Result<Value>(Error(v.GetError()));
					}
					case ValueType::Vec3:
					case ValueType::Color3:
					{
						Result<glm::vec3> v = ReadYamlVector<3>(node);
						if (v.IsError())
							return Error(v.GetError());
						return context.ExpectedType == ValueType::Color3 ? Value::Color3(*v) : Value::Vec3(*v);
					}
					case ValueType::Vec4:
					case ValueType::Color4:
					{
						Result<glm::vec4> v = ReadYamlVector<4>(node);
						if (v.IsError())
							return Error(v.GetError());
						return context.ExpectedType == ValueType::Color4 ? Value::Color4(*v) : Value::Vec4(*v);
					}
					case ValueType::Quat:
					{
						if (node.IsSequence() && node.size() == 4)
						{
							Result<glm::vec4> xyzw = ReadYamlVector<4>(node);
							if (xyzw.IsError())
								return Error(xyzw.GetError());
							const glm::quat rotation(xyzw->w, xyzw->x, xyzw->y, xyzw->z);
							const float length = glm::length(rotation);
							if (!std::isfinite(length) || length < 1e-6f)
								return Error("the rotation is not a valid quaternion");
							return Value::Quat(rotation / length);
						}
						Result<glm::vec3> euler = ReadYamlVector<3>(node);
						if (euler.IsError())
							return Error("expected Euler degrees [x, y, z]: {}", euler.GetError());
						return Value::Quat(Math::EulerDegreesToQuat(*euler));
					}
					case ValueType::Enum:
						if (!node.IsScalar())
							return Error("expected a name, got {}", Describe(node));
						return ReadEnum(node.Scalar(), context);
					case ValueType::Entity:
					{
						if (!node.IsScalar())
							return Error("expected an entity ID, got {}", Describe(node));
						Result<uint64_t> id = ParseID(node.Scalar());
						if (id.IsError())
							return Error(id.GetError());
						return Value::Entity(*id);
					}
					case ValueType::Asset:
						if (!node.IsDefined() || node.IsNull())
							return Value::Asset(0, context.AssetFilter);
						if (!node.IsScalar())
							return Error("expected an asset handle or path, got {}", Describe(node));
						return ResolveAsset(node.Scalar(), context);
					case ValueType::Array:
					{
						if (!node.IsDefined() || node.IsNull())
							return Value::Array();
						if (!node.IsSequence())
							return Error("expected a sequence, got {}", Describe(node));
						ValueReadContext elementContext = context;
						elementContext.ExpectedType = context.ElementType;
						elementContext.ElementType = ValueType::None;
						ValueArray elements;
						size_t index = 0;
						for (const YAML::Node& element : node)
						{
							Result<Value> read = ReadYaml(element, elementContext, depth + 1, budget);
							if (read.IsError())
								return Error("element {}: {}", index, read.GetError());
							elements.push_back(std::move(*read));
							index++;
						}
						return Value::Array(std::move(elements));
					}
					case ValueType::Map:
					{
						if (!node.IsMap())
							return Error("expected a map, got {}", Describe(node));
						ValueReadContext none = context;
						none.ExpectedType = ValueType::None;
						return ReadYaml(node, none, depth, budget);
					}
				}
				return Error("unsupported value type");
			}
		}

	}

	nlohmann::json ValueToJson(const Value& value, const ValueWriteContext& context)
	{
		auto numbers = [](std::initializer_list<float> values) {
			nlohmann::json array = nlohmann::json::array();
			for (float component : values)
				array.push_back(std::isfinite(component) ? nlohmann::json(component) : nlohmann::json(nullptr));
			return array;
		};

		switch (value.GetType())
		{
			case ValueType::None: return nullptr;
			case ValueType::Bool: return value.GetBool();
			case ValueType::Int: return value.GetInt();
			case ValueType::Float: return std::isfinite(value.GetFloat()) ? nlohmann::json(value.GetFloat()) : nlohmann::json(nullptr);
			case ValueType::String: return value.GetString();
			case ValueType::Vec2:
			{
				const glm::vec2 v = value.GetVec2();
				return numbers({ v.x, v.y });
			}
			case ValueType::Vec3:
			case ValueType::Color3:
			{
				const glm::vec3 v = value.GetVec3();
				return numbers({ v.x, v.y, v.z });
			}
			case ValueType::Vec4:
			case ValueType::Color4:
			{
				const glm::vec4 v = value.GetVec4();
				return numbers({ v.x, v.y, v.z, v.w });
			}
			case ValueType::Quat:
			{
				const glm::vec3 euler = Math::QuatToEulerDegrees(value.GetQuat());
				return numbers({ euler.x, euler.y, euler.z });
			}
			case ValueType::Enum:
			{
				const int64_t index = value.GetEnum();
				if (context.EnumNames && index >= 0 && index < static_cast<int64_t>(context.EnumNames->size()))
					return (*context.EnumNames)[static_cast<size_t>(index)];
				return index;
			}
			case ValueType::Entity: return std::to_string(static_cast<uint64_t>(value.GetEntity()));
			case ValueType::Asset: return std::to_string(static_cast<uint64_t>(value.GetAsset().Handle));
			case ValueType::Array:
			{
				nlohmann::json array = nlohmann::json::array();
				for (const Value& element : value.GetArray())
					array.push_back(ValueToJson(element));
				return array;
			}
			case ValueType::Map:
			{
				nlohmann::json object = nlohmann::json::object();
				for (const auto& [key, element] : value.GetMap())
					object[key] = ValueToJson(element);
				return object;
			}
		}
		return nullptr;
	}

	namespace {

		Result<Value> ReadJson(const nlohmann::json& json, const ValueReadContext& context, uint32_t depth);

	}

	Result<Value> ValueFromJson(const nlohmann::json& json, const ValueReadContext& context)
	{
		return ReadJson(json, context, 0);
	}

	namespace {

		Result<Value> ReadJson(const nlohmann::json& json, const ValueReadContext& context, uint32_t depth)
		{
			if (depth > MaxNestingDepth)
				return Error("the data is nested deeper than {} levels", MaxNestingDepth);
			if (json.is_binary() || json.is_discarded())
				return Error("unsupported JSON value");

			auto readVector = [&json](int count) -> Result<glm::vec4> {
				if (!json.is_array() || static_cast<int>(json.size()) != count)
					return Error("expected an array of {} numbers", count);
				glm::vec4 result(0.0f);
				for (int i = 0; i < count; i++)
				{
					if (!json[static_cast<size_t>(i)].is_number())
						return Error("element {} is not a number", i);
					const double component = json[static_cast<size_t>(i)].get<double>();
					if (!IsStorableAsFloat(component))
						return Error("element {} is not a finite number", i);
					result[i] = static_cast<float>(component);
				}
				return result;
			};

			auto readID = [&json]() -> Result<uint64_t> {
				if (json.is_number_unsigned())
					return json.get<uint64_t>();
				if (json.is_number_integer() && json.get<int64_t>() >= 0)
					return static_cast<uint64_t>(json.get<int64_t>());
				if (json.is_string())
					return ParseID(json.get<std::string>());
				return Error("expected an ID (a string or a non-negative integer)");
			};

			switch (context.ExpectedType)
			{
				case ValueType::None:
				{
					if (json.is_null())
						return Value();
					if (json.is_boolean())
						return Value::Bool(json.get<bool>());
					if (json.is_number_unsigned() && json.get<uint64_t>() > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
						return Value::Entity(UUID(json.get<uint64_t>())); // only 64-bit IDs exceed the int64 range
					if (json.is_number_integer())
						return Value::Int(json.get<int64_t>());
					if (json.is_number_float())
						return Value::Float(json.get<double>());
					if (json.is_string())
						return Value::String(json.get<std::string>());
					ValueReadContext elementContext = context;
					if (json.is_array())
					{
						ValueArray elements;
						for (const nlohmann::json& element : json)
						{
							Result<Value> read = ReadJson(element, elementContext, depth + 1);
							if (read.IsError())
								return read;
							elements.push_back(std::move(*read));
						}
						return Value::Array(std::move(elements));
					}
					ValueMap entries;
					for (const auto& [key, element] : json.items())
					{
						Result<Value> read = ReadJson(element, elementContext, depth + 1);
						if (read.IsError())
							return Error("{}: {}", key, read.GetError());
						entries.emplace_back(key, std::move(*read));
					}
					return Value::Map(std::move(entries));
				}
				case ValueType::Bool:
					if (!json.is_boolean())
						return Error("expected true or false");
					return Value::Bool(json.get<bool>());
				case ValueType::Int:
				{
					if (json.is_number_unsigned())
					{
						if (json.get<uint64_t>() > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
							return Error("{} is out of range", json.get<uint64_t>());
						return Value::Int(static_cast<int64_t>(json.get<uint64_t>()));
					}
					if (json.is_number_integer())
						return Value::Int(json.get<int64_t>());
					if (!json.is_number_float())
						return Error("expected a whole number");
					Result<int64_t> integer = Value::Float(json.get<double>()).ToInt();
					if (integer.IsError())
						return Error(integer.GetError());
					return Value::Int(*integer);
				}
				case ValueType::Float:
					if (!json.is_number())
						return Error("expected a number");
					return Value::Float(json.get<double>());
				case ValueType::String:
					if (!json.is_string())
						return Error("expected a string");
					return Value::String(json.get<std::string>());
				case ValueType::Vec2:
				{
					Result<glm::vec4> v = readVector(2);
					return v.IsOk() ? Result<Value>(Value::Vec2(glm::vec2(*v))) : Result<Value>(Error(v.GetError()));
				}
				case ValueType::Vec3:
				case ValueType::Color3:
				{
					Result<glm::vec4> v = readVector(3);
					if (v.IsError())
						return Error(v.GetError());
					return context.ExpectedType == ValueType::Color3 ? Value::Color3(glm::vec3(*v)) : Value::Vec3(glm::vec3(*v));
				}
				case ValueType::Vec4:
				case ValueType::Color4:
				{
					Result<glm::vec4> v = readVector(4);
					if (v.IsError())
						return Error(v.GetError());
					return context.ExpectedType == ValueType::Color4 ? Value::Color4(*v) : Value::Vec4(*v);
				}
				case ValueType::Quat:
				{
					if (json.is_array() && json.size() == 4)
					{
						Result<glm::vec4> xyzw = readVector(4);
						if (xyzw.IsError())
							return Error(xyzw.GetError());
						const glm::quat rotation(xyzw->w, xyzw->x, xyzw->y, xyzw->z);
						if (glm::length(rotation) < 1e-6f)
							return Error("the rotation is not a valid quaternion");
						return Value::Quat(glm::normalize(rotation));
					}
					Result<glm::vec4> euler = readVector(3);
					if (euler.IsError())
						return Error("expected Euler degrees [x, y, z]: {}", euler.GetError());
					return Value::Quat(Math::EulerDegreesToQuat(glm::vec3(*euler)));
				}
				case ValueType::Enum:
					if (json.is_number_integer())
						return Value::Enum(json.get<int64_t>());
					if (json.is_string())
						return ReadEnum(json.get<std::string>(), context);
					return Error("expected an enum name or index");
				case ValueType::Entity:
				{
					Result<uint64_t> id = readID();
					if (id.IsError())
						return Error(id.GetError());
					return Value::Entity(*id);
				}
				case ValueType::Asset:
				{
					if (json.is_null())
						return Value::Asset(0, context.AssetFilter);
					if (json.is_string())
						return ResolveAsset(json.get<std::string>(), context);
					Result<uint64_t> id = readID();
					if (id.IsError())
						return Error(id.GetError());
					return Value::Asset(*id, context.AssetFilter);
				}
				case ValueType::Array:
				{
					if (!json.is_array())
						return Error("expected an array");
					ValueReadContext elementContext = context;
					elementContext.ExpectedType = context.ElementType;
					elementContext.ElementType = ValueType::None;
					ValueArray elements;
					for (size_t i = 0; i < json.size(); i++)
					{
						Result<Value> read = ReadJson(json[i], elementContext, depth + 1);
						if (read.IsError())
							return Error("element {}: {}", i, read.GetError());
						elements.push_back(std::move(*read));
					}
					return Value::Array(std::move(elements));
				}
				case ValueType::Map:
				{
					if (!json.is_object())
						return Error("expected an object");
					ValueReadContext none = context;
					none.ExpectedType = ValueType::None;
					return ReadJson(json, none, depth);
				}
			}
			return Error("unsupported value type");
		}

	}

}
