#include "mppch.h"
#include "ScriptPrefs.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <yaml-cpp/yaml.h>

namespace Melaphyre {

	namespace {

		Result<void> ValidateKey(std::string_view key)
		{
			if (key.empty())
				return Error("Prefs keys must not be empty");
			if (key.size() > ScriptPrefs::MaxKeyLength)
				return Error("Prefs key is longer than {} bytes", ScriptPrefs::MaxKeyLength);
			if (!Unicode::IsValidUTF8(key))
				return Error("Prefs key is not valid UTF-8");
			return {};
		}

		// One section per value type keeps the file readable and the types exact.
		Result<void> ReadSection(const YAML::Node& root, const char* name, ValueType type, std::map<std::string, Value, std::less<>>& entries)
		{
			const YAML::Node section = root[name];
			if (!section || section.IsNull())
				return {};
			if (!section.IsMap())
				return Error("{} must be a map", name);
			for (const auto& entry : section)
			{
				if (!entry.first.IsScalar() || !entry.second.IsScalar())
					return Error("{} must map names to plain values", name);
				const std::string key = entry.first.as<std::string>();
				if (Result<void> valid = ValidateKey(key); valid.IsError())
					return Error("{}: {}", name, valid.GetError());
				if (entries.size() >= ScriptPrefs::MaxEntries)
					return Error("more than {} entries", ScriptPrefs::MaxEntries);
				switch (type)
				{
					case ValueType::String:
					{
						std::string value = entry.second.as<std::string>();
						if (value.size() > ScriptPrefs::MaxStringLength || !Unicode::IsValidUTF8(value))
							return Error("{}.{}: the value is too long or not valid UTF-8", name, key);
						entries[key] = Value::String(std::move(value));
						break;
					}
					case ValueType::Float:
					{
						const double value = entry.second.as<double>();
						if (!std::isfinite(value))
							return Error("{}.{} is not a finite number", name, key);
						entries[key] = Value::Float(value);
						break;
					}
					default:
						entries[key] = Value::Bool(entry.second.as<bool>());
						break;
				}
			}
			return {};
		}

	}

	void ScriptPrefs::Bind(const std::filesystem::path& file)
	{
		if (file == m_File)
			return;
		if (m_Dirty)
		{
			if (Result<void> saved = Save(); saved.IsError())
				MP_CORE_ERROR("Prefs could not be saved before switching files: {}", saved.GetError());
		}
		m_File = file;
		m_Entries.clear();
		m_Loaded = false;
		m_Dirty = false;
	}

	void ScriptPrefs::EnsureLoaded()
	{
		if (m_Loaded)
			return;
		m_Loaded = true;
		if (m_File.empty() || !FileSystem::Exists(m_File))
			return;
		Result<std::string> text = FileSystem::ReadText(m_File);
		if (text.IsError())
		{
			MP_CORE_WARN("Prefs could not be read, starting empty: {}", text.GetError());
			return;
		}
		Result<std::map<std::string, Value, std::less<>>> entries = Deserialize(*text);
		if (entries.IsError())
		{
			MP_CORE_WARN("Prefs file '{}' is invalid, starting empty: {}", m_File, entries.GetError());
			return;
		}
		m_Entries = std::move(entries).GetValue();
	}

	std::optional<std::string> ScriptPrefs::GetString(std::string_view key)
	{
		EnsureLoaded();
		auto it = m_Entries.find(key);
		if (it == m_Entries.end() || it->second.GetType() != ValueType::String)
			return std::nullopt;
		return it->second.GetString();
	}

	std::optional<double> ScriptPrefs::GetNumber(std::string_view key)
	{
		EnsureLoaded();
		auto it = m_Entries.find(key);
		if (it == m_Entries.end() || it->second.GetType() != ValueType::Float)
			return std::nullopt;
		return it->second.GetFloat();
	}

	std::optional<bool> ScriptPrefs::GetBool(std::string_view key)
	{
		EnsureLoaded();
		auto it = m_Entries.find(key);
		if (it == m_Entries.end() || it->second.GetType() != ValueType::Bool)
			return std::nullopt;
		return it->second.GetBool();
	}

	Result<void> ScriptPrefs::SetString(std::string_view key, std::string_view value)
	{
		if (value.size() > MaxStringLength)
			return Error("Prefs value for '{}' is longer than {} bytes", key, MaxStringLength);
		if (!Unicode::IsValidUTF8(value))
			return Error("Prefs value for '{}' is not valid UTF-8", key);
		return Set(key, Value::String(std::string(value)));
	}

	Result<void> ScriptPrefs::SetNumber(std::string_view key, double value)
	{
		if (!std::isfinite(value))
			return Error("Prefs value for '{}' is not a finite number", key);
		return Set(key, Value::Float(value));
	}

	Result<void> ScriptPrefs::SetBool(std::string_view key, bool value)
	{
		return Set(key, Value::Bool(value));
	}

	Result<void> ScriptPrefs::Set(std::string_view key, Value value)
	{
		if (Result<void> valid = ValidateKey(key); valid.IsError())
			return valid;
		EnsureLoaded();
		auto it = m_Entries.find(key);
		if (it == m_Entries.end())
		{
			if (m_Entries.size() >= MaxEntries)
				return Error("Prefs holds the maximum of {} keys", MaxEntries);
			m_Entries.emplace(std::string(key), std::move(value));
		}
		else
			it->second = std::move(value);
		m_Dirty = true;
		return {};
	}

	bool ScriptPrefs::HasKey(std::string_view key)
	{
		EnsureLoaded();
		return m_Entries.find(key) != m_Entries.end();
	}

	void ScriptPrefs::DeleteKey(std::string_view key)
	{
		EnsureLoaded();
		if (auto it = m_Entries.find(key); it != m_Entries.end())
		{
			m_Entries.erase(it);
			m_Dirty = true;
		}
	}

	void ScriptPrefs::DeleteAll()
	{
		EnsureLoaded();
		if (!m_Entries.empty())
			m_Dirty = true;
		m_Entries.clear();
	}

	Result<void> ScriptPrefs::Save()
	{
		if (m_File.empty())
			return Error("no Prefs file is bound");
		EnsureLoaded();
		if (Result<void> created = FileSystem::CreateDirectories(m_File.parent_path()); created.IsError())
			return created;
		if (Result<void> written = FileSystem::WriteTextAtomic(m_File, Serialize(m_Entries)); written.IsError())
			return written;
		m_Dirty = false;
		return {};
	}

	std::string ScriptPrefs::Serialize(const std::map<std::string, Value, std::less<>>& entries)
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << FileVersion;
		const std::pair<const char*, ValueType> sections[] = { { "Strings", ValueType::String }, { "Numbers", ValueType::Float }, { "Bools", ValueType::Bool } };
		for (const auto& [name, type] : sections)
		{
			out << YAML::Key << name << YAML::Value << YAML::BeginMap;
			for (const auto& [key, value] : entries)
			{
				if (value.GetType() != type)
					continue;
				out << YAML::Key << key << YAML::Value;
				if (type == ValueType::String)
					out << YAML::DoubleQuoted << value.GetString();
				else if (type == ValueType::Float)
					out << FormatNumber(value.GetFloat());
				else
					out << value.GetBool();
			}
			out << YAML::EndMap;
		}
		out << YAML::EndMap;
		return std::string(out.c_str()) + "\n";
	}

	Result<std::map<std::string, Value, std::less<>>> ScriptPrefs::Deserialize(std::string_view yaml)
	{
		try
		{
			const YAML::Node root = YAML::Load(std::string(yaml));
			if (!root.IsMap())
				return Error("the file is not a map");
			const YAML::Node version = root["FileVersion"];
			if (!version || version.as<int>() < 1 || version.as<int>() > FileVersion)
				return Error("unsupported FileVersion (expected 1 to {})", FileVersion);
			std::map<std::string, Value, std::less<>> entries;
			if (Result<void> read = ReadSection(root, "Strings", ValueType::String, entries); read.IsError())
				return Error(read.GetError());
			if (Result<void> read = ReadSection(root, "Numbers", ValueType::Float, entries); read.IsError())
				return Error(read.GetError());
			if (Result<void> read = ReadSection(root, "Bools", ValueType::Bool, entries); read.IsError())
				return Error(read.GetError());
			return entries;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("{}", exception.what());
		}
	}

}
