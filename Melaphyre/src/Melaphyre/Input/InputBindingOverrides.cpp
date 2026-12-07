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

		using OverrideMap = std::map<std::string, std::string, std::less<>>;

		struct OverrideStore
		{
			std::optional<std::filesystem::path> FileOverride;
			std::filesystem::path LoadedFile; // the file Entries came from
			OverrideMap Entries;
			bool Loaded = false;
			uint64_t Version = 0;
		};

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
			store.Version++;
			if (file.empty() || !FileSystem::Exists(file))
				return;
			Result<std::string> text = FileSystem::ReadText(file);
			if (text.IsError())
			{
				MP_CORE_WARN("Input binding overrides could not be read, using the project's bindings: {}", text.GetError());
				return;
			}
			Result<OverrideMap> entries = InputBindingOverrides::Deserialize(*text);
			if (entries.IsError())
			{
				MP_CORE_WARN("Input binding overrides file '{}' is invalid, using the project's bindings: {}", file, entries.GetError());
				return;
			}
			store.Entries = std::move(entries).GetValue();
		}

		// A failed save keeps the overrides for the session: the player's controls still work.
		void Save()
		{
			const OverrideStore& store = GetStore();
			if (store.LoadedFile.empty())
			{
				MP_CORE_WARN("Input binding overrides are not saved: there is no user data directory");
				return;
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
		return *directory / "Prefs" / (name + ".input.yaml");
	}

	std::string InputBindingOverrides::MakeKey(std::string_view map, std::string_view action, uint32_t slot)
	{
		return fmt::format("{}/{}/{}", map, action, slot);
	}

	std::optional<std::string> InputBindingOverrides::Find(std::string_view key)
	{
		EnsureLoaded();
		const OverrideMap& entries = GetStore().Entries;
		auto it = entries.find(key);
		if (it == entries.end())
			return std::nullopt;
		return it->second;
	}

	const std::map<std::string, std::string, std::less<>>& InputBindingOverrides::GetAll()
	{
		EnsureLoaded();
		return GetStore().Entries;
	}

	Result<void> InputBindingOverrides::Set(std::string_view key, std::string_view path)
	{
		if (Result<void> valid = ValidateKey(key); valid.IsError())
			return valid;
		Result<InputControl> control = InputControl::Parse(path);
		if (control.IsError())
			return Error(control.GetError());
		EnsureLoaded();
		OverrideStore& store = GetStore();
		const std::string canonical = control->GetPath();
		auto it = store.Entries.find(key);
		if (it != store.Entries.end() && it->second == canonical)
			return {};
		if (it == store.Entries.end() && store.Entries.size() >= MaxEntries)
			return Error("the input binding overrides hold the maximum of {} entries", MaxEntries);
		store.Entries[std::string(key)] = canonical;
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

	std::string InputBindingOverrides::Serialize(const std::map<std::string, std::string, std::less<>>& entries)
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << FileVersion;
		out << YAML::Key << "Overrides" << YAML::Value << YAML::BeginMap;
		for (const auto& [key, path] : entries)
			out << YAML::Key << key << YAML::Value << path;
		out << YAML::EndMap;
		out << YAML::EndMap;
		std::string text = out.c_str();
		text.push_back('\n');
		return text;
	}

	Result<std::map<std::string, std::string, std::less<>>> InputBindingOverrides::Deserialize(std::string_view yaml)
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
			OverrideMap entries;
			const YAML::Node overrides = root["Overrides"];
			if (!overrides || overrides.IsNull())
				return entries;
			if (!overrides.IsMap())
				return Error("Overrides must map slots to control paths");
			for (const auto& entry : overrides)
			{
				if (!entry.first.IsScalar() || !entry.second.IsScalar())
					return Error("Overrides must map slots to control paths");
				if (entries.size() >= MaxEntries)
					return Error("more than {} overrides", MaxEntries);
				const std::string key = entry.first.Scalar();
				if (Result<void> valid = ValidateKey(key); valid.IsError())
					return Error("Overrides: {}", valid.GetError());
				Result<InputControl> control = InputControl::Parse(entry.second.Scalar());
				if (control.IsError())
					return Error("Overrides.{}: {}", key, control.GetError());
				entries[key] = control->GetPath();
			}
			return entries;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid YAML: {}", exception.what());
		}
	}

}
