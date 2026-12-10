#include "mppch.h"
#include "InputBindingOverrides.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Input/InputActionSettings.h"
#include "Melaphyre/Input/InputControl.h"
#include "Melaphyre/Project/Project.h"

#include <yaml-cpp/yaml.h>

#include <charconv>

namespace Melaphyre {

	namespace {

		using OverrideMap = InputBindingOverrides::OverrideMap;

		struct OverrideStore
		{
			std::optional<std::filesystem::path> FileOverride;
			bool IsEditor = false;
			std::filesystem::path LoadedFile; // the file Entries came from
			OverrideMap Entries;
			bool Loaded = false;
			bool Protected = false;     // the file could not be read or is newer: never overwrite it
			bool MoveAsCorrupt = false; // the file could not be parsed: rename it before the first save
			uint64_t Version = 0;
		};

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

		OverrideStore& GetStore()
		{
			static OverrideStore s_Store;
			return s_Store;
		}

		std::string SanitizeProjectName(std::string_view name)
		{
			std::string result;
			for (const char character : name)
			{
				const bool safe = (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '-' || character == '_' || character == '.';
				result.push_back(safe ? character : '_');
			}
			if (result.empty() || result.front() == '.')
				result.insert(result.begin(), '_');
			return result;
		}

		// "<Map>/<Action>/<slot>": two valid names and a slot below the most a binding list can hold.
		Result<void> ValidateKey(std::string_view key)
		{
			const size_t first = key.find('/');
			const size_t last = key.rfind('/');
			if (first == std::string_view::npos || first == last)
				return Error("'{}' is not an override key (<Map>/<Action>/<slot>)", key);
			const std::string_view map = key.substr(0, first);
			const std::string_view action = key.substr(first + 1, last - first - 1);
			const std::string_view slot = key.substr(last + 1);
			if (!InputActionSettings::IsValidName(map) || !InputActionSettings::IsValidName(action) || !Unicode::IsValidUTF8(key))
				return Error("'{}' does not name a map and an action", key);
			uint32_t index = 0;
			const auto [end, error] = std::from_chars(slot.data(), slot.data() + slot.size(), index);
			if (slot.empty() || error != std::errc() || end != slot.data() + slot.size() || index >= InputActionSettings::MaxBindingsPerAction * InputBindingDefinition::MaxParts)
				return Error("'{}' has no valid slot number", key);
			return {};
		}

		void EnsureLoaded()
		{
			OverrideStore& store = GetStore();
			if (store.Loaded)
				return;
			const std::filesystem::path file = InputBindingOverrides::GetFile();
			store.Loaded = true;
			store.LoadedFile = file;
			store.Entries.clear();
			store.Protected = false;
			store.MoveAsCorrupt = false;
			store.Version++;
			if (file.empty() || !FileSystem::Exists(file))
				return;
			Result<std::string> text = FileSystem::ReadText(file);
			if (text.IsError())
			{
				// Perhaps only for now (another program holds the file): keep it as it is.
				store.Protected = true;
				MP_CORE_WARN("Input binding overrides could not be read, using the project's bindings (changes are not saved this session): {}", text.GetError());
				return;
			}
			if (ReadFileVersion(*text) > InputBindingOverrides::FileVersion)
			{
				store.Protected = true;
				MP_CORE_WARN("Input binding overrides file '{}' was written by a newer engine; it is not used or overwritten", file);
				return;
			}
			Result<InputBindingOverrides::ParsedFile> parsed = InputBindingOverrides::Deserialize(*text);
			if (parsed.IsError())
			{
				store.MoveAsCorrupt = true;
				MP_CORE_WARN("Input binding overrides file '{}' is invalid, using the project's bindings (it is kept as .corrupt at the next save): {}", file, parsed.GetError());
				return;
			}
			for (const std::string& skipped : parsed->Skipped)
				MP_CORE_WARN("Input binding overrides file '{}': skipping {}", file, skipped);
			store.Entries = std::move(parsed->Entries);
		}

		// A failed save keeps the overrides for the session: the player's controls still work.
		void Save()
		{
			OverrideStore& store = GetStore();
			if (store.LoadedFile.empty())
			{
				MP_CORE_WARN("Input binding overrides are not saved: there is no user data directory");
				return;
			}
			if (store.Protected)
			{
				MP_CORE_WARN("Input binding overrides are not saved: '{}' could not be read or is newer, and is left as it is", store.LoadedFile);
				return;
			}
			if (store.MoveAsCorrupt)
			{
				std::error_code error;
				std::filesystem::rename(store.LoadedFile, std::filesystem::path(store.LoadedFile).concat(".corrupt"), error);
				if (error)
				{
					MP_CORE_WARN("Input binding overrides are not saved: the invalid file '{}' could not be kept as .corrupt: {}", store.LoadedFile, error.message());
					return;
				}
				store.MoveAsCorrupt = false;
			}
			if (Result<void> created = FileSystem::CreateDirectories(store.LoadedFile.parent_path()); created.IsError())
			{
				MP_CORE_WARN("Input binding overrides could not be saved: {}", created.GetError());
				return;
			}
			if (Result<void> written = FileSystem::WriteTextAtomic(store.LoadedFile, InputBindingOverrides::Serialize(store.Entries)); written.IsError())
				MP_CORE_WARN("Input binding overrides could not be saved: {}", written.GetError());
		}

	}

	void InputBindingOverrides::SetFile(std::optional<std::filesystem::path> file)
	{
		GetStore().FileOverride = std::move(file);
		Reload();
	}

	std::filesystem::path InputBindingOverrides::GetFile()
	{
		const OverrideStore& store = GetStore();
		if (store.FileOverride)
			return *store.FileOverride;
		Result<std::filesystem::path> directory = FileSystem::GetUserDataDirectory();
		if (directory.IsError())
			return {};
		const Ref<Project>& project = Project::GetActive();
		const std::string name = SanitizeProjectName(project ? project->GetSettings().Name : std::string("Default"));
		const std::filesystem::path folder = *directory / "Prefs";
		return (store.IsEditor ? folder / "Editor" : folder) / (name + ".input.yaml");
	}

	void InputBindingOverrides::SetEditor(bool isEditor)
	{
		if (GetStore().IsEditor == isEditor)
			return;
		GetStore().IsEditor = isEditor;
		Reload();
	}

	std::string InputBindingOverrides::MakeKey(std::string_view map, std::string_view action, uint32_t slot)
	{
		return fmt::format("{}/{}/{}", map, action, slot);
	}

	std::optional<std::string> InputBindingOverrides::Find(std::string_view key)
	{
		std::optional<InputBindingOverride> entry = FindEntry(key);
		if (!entry)
			return std::nullopt;
		return entry->Path;
	}

	std::optional<InputBindingOverride> InputBindingOverrides::FindEntry(std::string_view key)
	{
		EnsureLoaded();
		const OverrideMap& entries = GetStore().Entries;
		auto it = entries.find(key);
		if (it == entries.end())
			return std::nullopt;
		return it->second;
	}

	const InputBindingOverrides::OverrideMap& InputBindingOverrides::GetAll()
	{
		EnsureLoaded();
		return GetStore().Entries;
	}

	bool InputBindingOverrides::CanSave()
	{
		EnsureLoaded();
		return !GetStore().Protected;
	}

	Result<void> InputBindingOverrides::Set(std::string_view key, std::string_view path, std::string_view defaultPath)
	{
		if (Result<void> valid = ValidateKey(key); valid.IsError())
			return valid;
		Result<InputControl> control = InputControl::Parse(path);
		if (control.IsError())
			return Error(control.GetError());
		InputBindingOverride entry;
		entry.Path = control->GetPath();
		if (!defaultPath.empty())
		{
			Result<InputControl> original = InputControl::Parse(defaultPath);
			if (original.IsError())
				return Error("default: {}", original.GetError());
			entry.Default = original->GetPath();
		}
		EnsureLoaded();
		OverrideStore& store = GetStore();
		auto it = store.Entries.find(key);
		if (it != store.Entries.end() && it->second == entry)
			return {};
		if (it == store.Entries.end() && store.Entries.size() >= MaxEntries)
			return Error("the input binding overrides hold the maximum of {} entries", MaxEntries);
		store.Entries[std::string(key)] = std::move(entry);
		store.Version++;
		Save();
		return {};
	}

	void InputBindingOverrides::Remove(std::string_view prefix)
	{
		EnsureLoaded();
		OverrideStore& store = GetStore();
		bool removed = false;
		for (auto it = store.Entries.lower_bound(prefix); it != store.Entries.end() && it->first.starts_with(prefix);)
		{
			it = store.Entries.erase(it);
			removed = true;
		}
		if (!removed)
			return;
		store.Version++;
		Save();
	}

	void InputBindingOverrides::RemoveKey(std::string_view key)
	{
		EnsureLoaded();
		OverrideStore& store = GetStore();
		auto it = store.Entries.find(key);
		if (it == store.Entries.end())
			return;
		store.Entries.erase(it);
		store.Version++;
		Save();
	}

	uint64_t InputBindingOverrides::GetVersion()
	{
		return GetStore().Version;
	}

	void InputBindingOverrides::Reload()
	{
		OverrideStore& store = GetStore();
		store.Loaded = false;
		store.Entries.clear();
		store.Version++;
	}

	std::string InputBindingOverrides::Serialize(const OverrideMap& entries)
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << FileVersion;
		out << YAML::Key << "Overrides" << YAML::Value << YAML::BeginMap;
		for (const auto& [key, entry] : entries)
		{
			out << YAML::Key << key << YAML::Value << YAML::Flow << YAML::BeginMap;
			out << YAML::Key << "Path" << YAML::Value << entry.Path;
			if (!entry.Default.empty())
				out << YAML::Key << "Default" << YAML::Value << entry.Default;
			out << YAML::EndMap;
		}
		out << YAML::EndMap;
		out << YAML::EndMap;
		std::string text = out.c_str();
		text.push_back('\n');
		return text;
	}

	Result<InputBindingOverrides::ParsedFile> InputBindingOverrides::Deserialize(std::string_view yaml)
	{
		try
		{
			const YAML::Node root = YAML::Load(std::string(yaml));
			if (!root.IsMap())
				return Error("not an input binding overrides file");
			int version = 0;
			if (!root["FileVersion"] || !YAML::convert<int>::decode(root["FileVersion"], version) || version < 1)
				return Error("invalid FileVersion");
			if (version > FileVersion)
				return Error("the file was written by a newer engine (FileVersion {})", version);
			ParsedFile parsed;
			const YAML::Node overrides = root["Overrides"];
			if (!overrides || overrides.IsNull())
				return parsed;
			if (!overrides.IsMap())
				return Error("Overrides must map slots to control paths");
			// Each entry on its own: one bad entry must not cost the player the others.
			for (const auto& entry : overrides)
			{
				if (!entry.first.IsScalar())
				{
					parsed.Skipped.push_back("an entry whose key is not text");
					continue;
				}
				const std::string key = entry.first.Scalar();
				if (parsed.Entries.size() >= MaxEntries)
				{
					parsed.Skipped.push_back(fmt::format("'{}' and later entries (more than {})", key, MaxEntries));
					break;
				}
				if (Result<void> valid = ValidateKey(key); valid.IsError())
				{
					parsed.Skipped.push_back(valid.GetError());
					continue;
				}
				// Version 1: "key: path"; version 2: "key: {Path, Default}".
				std::string path;
				std::string original;
				if (entry.second.IsScalar())
					path = entry.second.Scalar();
				else if (entry.second.IsMap() && entry.second["Path"] && entry.second["Path"].IsScalar())
				{
					path = entry.second["Path"].Scalar();
					if (const YAML::Node value = entry.second["Default"]; value && value.IsScalar())
						original = value.Scalar();
				}
				else
				{
					parsed.Skipped.push_back(fmt::format("'{}': expected a control path", key));
					continue;
				}
				Result<InputControl> control = InputControl::Parse(path);
				if (control.IsError())
				{
					parsed.Skipped.push_back(fmt::format("'{}': {}", key, control.GetError()));
					continue;
				}
				InputBindingOverride value;
				value.Path = control->GetPath();
				if (!original.empty())
				{
					Result<InputControl> parsedDefault = InputControl::Parse(original);
					if (parsedDefault.IsError())
					{
						parsed.Skipped.push_back(fmt::format("'{}': default: {}", key, parsedDefault.GetError()));
						continue;
					}
					value.Default = parsedDefault->GetPath();
				}
				parsed.Entries[key] = std::move(value);
			}
			return parsed;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid YAML: {}", exception.what());
		}
	}

}
