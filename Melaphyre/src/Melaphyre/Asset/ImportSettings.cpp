#include "mppch.h"
#include "ImportSettings.h"

#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <yaml-cpp/yaml.h>

namespace Melaphyre {

	namespace {

		void Warn(std::vector<std::string>* warnings, std::string message)
		{
			if (warnings)
				warnings->push_back(std::move(message));
		}

		std::string DescribeValue(const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::Bool: return value.GetBool() ? "true" : "false";
				case ValueType::Int: return std::to_string(value.GetInt());
				case ValueType::Float: return FormatNumber(value.GetFloat());
				case ValueType::String: return fmt::format("'{}'", value.GetString());
				default: return std::string(ValueTypeToString(value.GetType()));
			}
		}

		std::optional<uint64_t> ToHandle(const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::Asset: return static_cast<uint64_t>(value.GetAsset().Handle);
				case ValueType::Entity: return static_cast<uint64_t>(value.GetEntity());
				case ValueType::Int:
					if (value.GetInt() >= 0)
						return static_cast<uint64_t>(value.GetInt());
					return std::nullopt;
				default: return std::nullopt;
			}
		}

		// Values in a document, counting nested elements (YAML aliases can repeat a large node).
		size_t CountValues(const Value& value)
		{
			size_t count = 1;
			if (value.GetType() == ValueType::Array)
			{
				for (const Value& element : value.GetArray())
					count += CountValues(element);
			}
			else if (value.GetType() == ValueType::Map)
			{
				for (const auto& [key, element] : value.GetMap())
					count += CountValues(element);
			}
			return count;
		}

		int64_t RoundDownToPowerOfTwo(int64_t value)
		{
			int64_t result = 1;
			while (result <= value / 2)
				result *= 2;
			return result;
		}

		Value NormalizeValue(const ImportSettingInfo& info, const Value& value, std::vector<std::string>* warnings)
		{
			const auto useDefault = [&](std::string_view expected) {
				Warn(warnings, fmt::format("import setting '{}': {} is not {}; the default {} was used", info.Name, DescribeValue(value), expected, DescribeValue(info.Default)));
				return info.Default;
			};

			switch (info.Kind)
			{
				case ImportSettingKind::Bool:
					return value.GetType() == ValueType::Bool ? value : useDefault("true or false");
				case ImportSettingKind::Int:
				{
					Result<int64_t> number = value.ToInt();
					if (number.IsError())
						return useDefault("an integer");
					int64_t result = *number;
					if (static_cast<double>(result) < info.Min || static_cast<double>(result) > info.Max)
					{
						const int64_t clamped = static_cast<int64_t>(std::clamp(static_cast<double>(result), info.Min, info.Max));
						Warn(warnings, fmt::format("import setting '{}': {} is outside [{}, {}]; {} was used", info.Name, result, FormatNumber(info.Min), FormatNumber(info.Max), clamped));
						result = clamped;
					}
					if (info.PowerOfTwo && result > 0 && (result & (result - 1)) != 0)
					{
						const int64_t rounded = RoundDownToPowerOfTwo(result);
						Warn(warnings, fmt::format("import setting '{}': {} is not a power of two; {} was used", info.Name, result, rounded));
						result = rounded;
					}
					return Value::Int(result);
				}
				case ImportSettingKind::Float:
				{
					Result<double> number = value.ToFloat();
					if (number.IsError() || !std::isfinite(*number))
						return useDefault("a finite number");
					double result = *number;
					if (result < info.Min || result > info.Max)
					{
						const double clamped = std::clamp(result, info.Min, info.Max);
						Warn(warnings, fmt::format("import setting '{}': {} is outside [{}, {}]; {} was used", info.Name, FormatNumber(result), FormatNumber(info.Min), FormatNumber(info.Max), FormatNumber(clamped)));
						result = clamped;
					}
					return Value::Float(result);
				}
				case ImportSettingKind::Choice:
				{
					std::string text;
					if (value.GetType() == ValueType::String)
						text = value.GetString();
					else if (value.GetType() == ValueType::Int)
						text = std::to_string(value.GetInt());
					else
						return useDefault(fmt::format("one of {}", fmt::join(info.Choices, ", ")));

					for (const std::string& choice : info.Choices)
					{
						if (choice == text)
							return Value::String(choice);
					}
					for (const std::string& choice : info.Choices)
					{
						if (StringUtils::EqualsIgnoreCase(choice, text))
						{
							Warn(warnings, fmt::format("import setting '{}': '{}' was read as '{}'", info.Name, text, choice));
							return Value::String(choice);
						}
					}
					return useDefault(fmt::format("one of {}", fmt::join(info.Choices, ", ")));
				}
				case ImportSettingKind::String:
					return value.GetType() == ValueType::String ? value : useDefault("a string");
				case ImportSettingKind::StringList:
				{
					if (value.GetType() != ValueType::Array)
						return useDefault("a list of strings");
					ValueArray strings;
					for (const Value& element : value.GetArray())
					{
						if (element.GetType() == ValueType::String)
							strings.push_back(element);
						else
							Warn(warnings, fmt::format("import setting '{}': {} is not a string; it was dropped", info.Name, DescribeValue(element)));
					}
					return Value::Array(std::move(strings));
				}
				case ImportSettingKind::AssetMap:
				{
					if (value.GetType() != ValueType::Map)
						return useDefault("a map of asset handles");
					ValueMap entries;
					for (const auto& [key, element] : value.GetMap())
					{
						if (std::optional<uint64_t> handle = ToHandle(element))
							entries.emplace_back(key, Value::Asset(*handle));
						else
							Warn(warnings, fmt::format("import setting '{}': '{}' is not an asset handle; it was dropped", info.Name, key));
					}
					return Value::Map(std::move(entries));
				}
			}
			return info.Default;
		}

		void WriteSettingValue(YAML::Emitter& out, const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::Bool: out << (value.GetBool() ? "true" : "false"); break;
				case ValueType::Int: out << value.GetInt(); break;
				case ValueType::Float: out << FormatNumber(value.GetFloat()); break;
				case ValueType::Asset: out << static_cast<uint64_t>(value.GetAsset().Handle); break;
				case ValueType::Entity: out << static_cast<uint64_t>(value.GetEntity()); break;
				case ValueType::Array:
					out << YAML::Flow << YAML::BeginSeq;
					for (const Value& element : value.GetArray())
						WriteSettingValue(out, element);
					out << YAML::EndSeq;
					break;
				case ValueType::Map:
					out << YAML::Flow << YAML::BeginMap;
					for (const auto& [key, element] : value.GetMap())
					{
						out << YAML::Key << key << YAML::Value;
						WriteSettingValue(out, element);
					}
					out << YAML::EndMap;
					break;
				default: WriteValue(out, value); break;
			}
		}

	}

	ImportSettingInfo ImportSettingInfo::MakeBool(std::string name, bool defaultValue, std::string description)
	{
		ImportSettingInfo info;
		info.Name = std::move(name);
		info.Kind = ImportSettingKind::Bool;
		info.Default = Value::Bool(defaultValue);
		info.Description = std::move(description);
		return info;
	}

	ImportSettingInfo ImportSettingInfo::MakeInt(std::string name, int64_t defaultValue, int64_t min, int64_t max, std::string description)
	{
		ImportSettingInfo info;
		info.Name = std::move(name);
		info.Kind = ImportSettingKind::Int;
		info.Default = Value::Int(defaultValue);
		info.Min = static_cast<double>(min);
		info.Max = static_cast<double>(max);
		info.Description = std::move(description);
		return info;
	}

	ImportSettingInfo ImportSettingInfo::MakeFloat(std::string name, double defaultValue, double min, double max, std::string description)
	{
		ImportSettingInfo info;
		info.Name = std::move(name);
		info.Kind = ImportSettingKind::Float;
		info.Default = Value::Float(defaultValue);
		info.Min = min;
		info.Max = max;
		info.Description = std::move(description);
		return info;
	}

	ImportSettingInfo ImportSettingInfo::MakeChoice(std::string name, std::string defaultValue, std::vector<std::string> choices, std::string description)
	{
		ImportSettingInfo info;
		info.Name = std::move(name);
		info.Kind = ImportSettingKind::Choice;
		info.Default = Value::String(std::move(defaultValue));
		info.Choices = std::move(choices);
		info.Description = std::move(description);
		return info;
	}

	ImportSettingInfo ImportSettingInfo::MakeString(std::string name, std::string defaultValue, std::string description)
	{
		ImportSettingInfo info;
		info.Name = std::move(name);
		info.Kind = ImportSettingKind::String;
		info.Default = Value::String(std::move(defaultValue));
		info.Description = std::move(description);
		return info;
	}

	ImportSettingInfo ImportSettingInfo::MakeStringList(std::string name, std::vector<std::string> defaultValue, std::string description)
	{
		ValueArray elements;
		for (std::string& element : defaultValue)
			elements.push_back(Value::String(std::move(element)));

		ImportSettingInfo info;
		info.Name = std::move(name);
		info.Kind = ImportSettingKind::StringList;
		info.Default = Value::Array(std::move(elements));
		info.Description = std::move(description);
		return info;
	}

	ImportSettingInfo ImportSettingInfo::MakeAssetMap(std::string name, std::string description)
	{
		ImportSettingInfo info;
		info.Name = std::move(name);
		info.Kind = ImportSettingKind::AssetMap;
		info.Default = Value::Map();
		info.Description = std::move(description);
		return info;
	}

	ImportSettings ImportSettings::FromSchema(const ImportSettingsSchema& schema)
	{
		ImportSettings settings;
		for (const ImportSettingInfo& info : schema)
			settings.m_Entries.emplace_back(info.Name, info.Default);
		return settings;
	}

	const Value* ImportSettings::Find(std::string_view name) const
	{
		for (const auto& [key, value] : m_Entries)
		{
			if (key == name)
				return &value;
		}
		return nullptr;
	}

	void ImportSettings::Set(std::string name, Value value)
	{
		for (auto& [key, existing] : m_Entries)
		{
			if (key == name)
			{
				existing = std::move(value);
				return;
			}
		}
		m_Entries.emplace_back(std::move(name), std::move(value));
	}

	bool ImportSettings::Remove(std::string_view name)
	{
		const auto it = std::find_if(m_Entries.begin(), m_Entries.end(), [&](const auto& entry) { return entry.first == name; });
		if (it == m_Entries.end())
			return false;
		m_Entries.erase(it);
		return true;
	}

	bool ImportSettings::GetBool(std::string_view name, bool fallback) const
	{
		const Value* value = Find(name);
		return value && value->GetType() == ValueType::Bool ? value->GetBool() : fallback;
	}

	int64_t ImportSettings::GetInt(std::string_view name, int64_t fallback) const
	{
		const Value* value = Find(name);
		if (!value)
			return fallback;
		Result<int64_t> number = value->ToInt();
		return number ? *number : fallback;
	}

	double ImportSettings::GetFloat(std::string_view name, double fallback) const
	{
		const Value* value = Find(name);
		if (!value)
			return fallback;
		Result<double> number = value->ToFloat();
		return number && std::isfinite(*number) ? *number : fallback;
	}

	std::string ImportSettings::GetString(std::string_view name, std::string_view fallback) const
	{
		const Value* value = Find(name);
		return value && value->GetType() == ValueType::String ? value->GetString() : std::string(fallback);
	}

	std::vector<std::string> ImportSettings::GetStringList(std::string_view name) const
	{
		std::vector<std::string> strings;
		const Value* value = Find(name);
		if (!value || value->GetType() != ValueType::Array)
			return strings;
		for (const Value& element : value->GetArray())
		{
			if (element.GetType() == ValueType::String)
				strings.push_back(element.GetString());
		}
		return strings;
	}

	AssetHandle ImportSettings::GetAssetMapEntry(std::string_view name, std::string_view key) const
	{
		const Value* value = Find(name);
		if (!value || value->GetType() != ValueType::Map)
			return 0;
		const Value* entry = value->Find(key);
		if (!entry)
			return 0;
		return ToHandle(*entry).value_or(0);
	}

	void ImportSettings::Normalize(const ImportSettingsSchema& schema, std::vector<std::string>* warnings)
	{
		ValueMap normalized;
		normalized.reserve(schema.size());
		for (const ImportSettingInfo& info : schema)
		{
			const Value* value = Find(info.Name);
			normalized.emplace_back(info.Name, value ? NormalizeValue(info, *value, warnings) : info.Default);
		}

		for (const auto& [key, value] : m_Entries)
		{
			const bool known = std::any_of(schema.begin(), schema.end(), [&](const ImportSettingInfo& info) { return info.Name == key; });
			if (!known)
				Warn(warnings, fmt::format("unknown import setting '{}' was ignored", key));
		}
		m_Entries = std::move(normalized);
	}

	void ImportSettingsSerializer::Write(YAML::Emitter& out, const ImportSettings& settings, bool flow)
	{
		if (flow)
			out << YAML::Flow;
		out << YAML::BeginMap;
		for (const auto& [key, value] : settings.GetEntries())
		{
			out << YAML::Key << key << YAML::Value;
			WriteSettingValue(out, value);
		}
		out << YAML::EndMap;
	}

	Result<ImportSettings> ImportSettingsSerializer::Read(const YAML::Node& node)
	{
		ImportSettings settings;
		if (!node || node.IsNull())
			return settings;
		if (!node.IsMap())
			return Error("'Settings' must be a map");

		// One element budget for the whole map (ReadValue limits each value on its own).
		constexpr size_t MaxValues = 100000;
		size_t values = 0;
		try
		{
			for (const auto& entry : node)
			{
				if (!entry.first.IsScalar())
					return Error("'Settings' has a key that is not a name");
				Result<Value> value = ReadValue(entry.second);
				if (value.IsError())
					return Error("setting '{}': {}", entry.first.Scalar(), value.GetError());
				values += CountValues(*value);
				if (values > MaxValues)
					return Error("'Settings' holds more than {} values", MaxValues);
				settings.Set(entry.first.Scalar(), std::move(*value));
			}
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid settings: {}", exception.what());
		}
		return settings;
	}

}
