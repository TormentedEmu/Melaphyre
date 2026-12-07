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

		// The FileVersion a document declares (0 when it cannot be told).
		int ReadFileVersion(std::string_view yaml)
		{
			try
			{
				const YAML::Node root = YAML::Load(std::string(yaml));
				int version = 0;
				if (root.IsMap() && root["FileVersion"] && YAML::convert<int>::decode(root["FileVersion"], version))
					return version;
			}
			catch (const YAML::Exception&)
			{
			}
			return 0;
		}

		// One section per value type keeps the file readable and the types exact. Each entry on its own: one
		// bad entry must not cost the player the others.
		void ReadSection(const YAML::Node& root, const char* name, ValueType type, ScriptPrefs::ParsedFile& parsed)
		{
			const YAML::Node section = root[name];
			if (!section || section.IsNull())
				return;
			if (!section.IsMap())
			{
				parsed.Skipped.push_back(fmt::format("{}: it must be a map", name));
				return;
			}
			for (const auto& entry : section)
			{
				if (!entry.first.IsScalar())
				{
					parsed.Skipped.push_back(fmt::format("{}: an entry whose key is not text", name));
					continue;
				}
				const std::string key = entry.first.Scalar();
				if (Result<void> valid = ValidateKey(key); valid.IsError())
				{
					parsed.Skipped.push_back(fmt::format("{}: {}", name, valid.GetError()));
					continue;
				}
				if (parsed.Entries.size() >= ScriptPrefs::MaxEntries)
				{
					parsed.Skipped.push_back(fmt::format("{}.{} and later entries (more than {})", name, key, ScriptPrefs::MaxEntries));
					return;
				}
				if (!entry.second.IsScalar())
				{
					parsed.Skipped.push_back(fmt::format("{}.{}: expected a plain value", name, key));
					continue;
				}
				switch (type)
				{
					case ValueType::String:
					{
						std::string value = entry.second.Scalar();
						if (value.size() > ScriptPrefs::MaxStringLength || !Unicode::IsValidUTF8(value))
						{
							parsed.Skipped.push_back(fmt::format("{}.{}: the value is too long or not valid UTF-8", name, key));
							continue;
						}
						parsed.Entries[key] = Value::String(std::move(value));
						break;
					}
					case ValueType::Float:
					{
						double value = 0.0;
						if (!YAML::convert<double>::decode(entry.second, value) || !std::isfinite(value))
						{
							parsed.Skipped.push_back(fmt::format("{}.{}: not a finite number", name, key));
							continue;
						}
						parsed.Entries[key] = Value::Float(value);
						break;
					}
					default:
					{
						bool value = false;
						if (!YAML::convert<bool>::decode(entry.second, value))
						{
							parsed.Skipped.push_back(fmt::format("{}.{}: not true or false", name, key));
							continue;
						}
						parsed.Entries[key] = Value::Bool(value);
						break;
					}
				}
			}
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
		m_Protected = false;
		m_MoveAsCorrupt = false;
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
			// Perhaps only for now (another program holds the file): keep it as it is.
			m_Protected = true;
			MP_CORE_WARN("Prefs could not be read, starting empty (the file is not overwritten this session): {}", text.GetError());
			return;
		}
		if (ReadFileVersion(*text) > FileVersion)
		{
			m_Protected = true;
			MP_CORE_WARN("Prefs file '{}' was written by a newer engine; it is not used or overwritten", m_File);
			return;
		}
		Result<ParsedFile> parsed = Deserialize(*text);
		if (parsed.IsError())
		{
			m_MoveAsCorrupt = true;
			MP_CORE_WARN("Prefs file '{}' is invalid, starting empty (it is kept as .corrupt at the next save): {}", m_File, parsed.GetError());
			return;
		}
		for (const std::string& skipped : parsed->Skipped)
			MP_CORE_WARN("Prefs file '{}': skipping {}", m_File, skipped);
		m_Entries = std::move(parsed->Entries);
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
		if (m_Protected)
			return Error("Prefs file '{}' could not be read or was written by a newer engine; it is left as it is (the values last for this session)", m_File);
		if (m_MoveAsCorrupt)
		{
			std::error_code error;
			std::filesystem::rename(m_File, std::filesystem::path(m_File).concat(".corrupt"), error);
			if (error)
				return Error("the invalid Prefs file '{}' could not be kept as .corrupt: {}", m_File, error.message());
			m_MoveAsCorrupt = false;
		}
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

	Result<ScriptPrefs::ParsedFile> ScriptPrefs::Deserialize(std::string_view yaml)
	{
		try
		{
			const YAML::Node root = YAML::Load(std::string(yaml));
			if (!root.IsMap())
				return Error("the file is not a map");
			int version = 0;
			if (!root["FileVersion"] || !YAML::convert<int>::decode(root["FileVersion"], version) || version < 1 || version > FileVersion)
				return Error("unsupported FileVersion (expected 1 to {})", FileVersion);
			ParsedFile parsed;
			ReadSection(root, "Strings", ValueType::String, parsed);
			ReadSection(root, "Numbers", ValueType::Float, parsed);
			ReadSection(root, "Bools", ValueType::Bool, parsed);
			return parsed;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("{}", exception.what());
		}
	}

}
