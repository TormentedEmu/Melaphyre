#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/Value.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// The persistent key/value store behind Lua's Prefs (Unity's PlayerPrefs): strings, numbers and
	// booleans per project, in a YAML file in the user data directory, written atomically. Loaded
	// lazily from the bound file; saved by Prefs.Save(), when Play stops and at engine shutdown.
	// Keys and values come from scripts, so sizes are limited. The file is the player's: invalid entries
	// are skipped with a warning; a file that cannot be read, or that a newer engine wrote, is never
	// overwritten (Save fails, values last for the session); an unparseable one is renamed to
	// <file>.corrupt before the next save.
	class ScriptPrefs
	{
	public:
		static constexpr int FileVersion = 1;
		static constexpr size_t MaxKeyLength = 256;
		static constexpr size_t MaxStringLength = 1024 * 1024;
		static constexpr size_t MaxEntries = 4096;

		// Switches to `file` (saving unsaved changes of the previous file first).
		void Bind(const std::filesystem::path& file);
		const std::filesystem::path& GetFile() const { return m_File; }

		// The stored value when it exists and has the asked type.
		std::optional<std::string> GetString(std::string_view key);
		std::optional<double> GetNumber(std::string_view key);
		std::optional<bool> GetBool(std::string_view key);
		Result<void> SetString(std::string_view key, std::string_view value);
		Result<void> SetNumber(std::string_view key, double value);
		Result<void> SetBool(std::string_view key, bool value);
		bool HasKey(std::string_view key);
		void DeleteKey(std::string_view key);
		void DeleteAll();

		Result<void> Save();
		bool IsDirty() const { return m_Dirty; }

		// The file format, for tests and tools. Deserialize skips invalid sections and entries (named in
		// `Skipped`) and fails only for files that are not Prefs files at all.
		struct ParsedFile
		{
			std::map<std::string, Value, std::less<>> Entries;
			std::vector<std::string> Skipped;
		};
		static std::string Serialize(const std::map<std::string, Value, std::less<>>& entries);
		static Result<ParsedFile> Deserialize(std::string_view yaml);
	private:
		void EnsureLoaded();
		Result<void> Set(std::string_view key, Value value);
	private:
		std::filesystem::path m_File;
		std::map<std::string, Value, std::less<>> m_Entries; // sorted: stable files
		bool m_Loaded = false;
		bool m_Dirty = false;
		bool m_Protected = false;     // the file could not be read or is newer: never overwrite it
		bool m_MoveAsCorrupt = false; // the file could not be parsed: rename it before the first save
	};

}
