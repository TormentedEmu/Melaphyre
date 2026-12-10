#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// One rebound slot: the player's control and the project's control the slot had when it was rebound. A
	// slot whose project control changed since (a binding inserted before it, another default) no longer
	// applies the override: slots are numbered by position.
	struct InputBindingOverride
	{
		std::string Path;
		std::string Default; // "" when unknown (files of version 1): the override applies whatever the slot holds

		bool operator==(const InputBindingOverride&) const = default;
	};

	// The player's rebound controls (Docs/Design/InputActions.md §4): control paths per action slot, kept
	// for the process (every running scene reads them) and saved after every change in a YAML file in the
	// user data directory, next to the Prefs (<user data>/Prefs/<project>.input.yaml), so they survive
	// restarts. Keys are "<Map>/<Action>/<slot>" (slots count from 0). The file is the player's: invalid
	// entries are skipped with a warning; a file that cannot be read, or that a newer engine wrote, is never
	// overwritten (changes then last for the session); an unparseable one is renamed to <file>.corrupt before
	// the next save.
	class InputBindingOverrides
	{
	public:
		using OverrideMap = std::map<std::string, InputBindingOverride, std::less<>>;

		static constexpr int FileVersion = 2;
		static constexpr size_t MaxEntries = 4096;

		// The file used from now on (tests and tools); std::nullopt restores the per-project default. The
		// overrides load lazily from the file on first use, and again after SetFile() or Reload() (the engine
		// reloads when another project becomes active).
		static void SetFile(std::optional<std::filesystem::path> file);
		static std::filesystem::path GetFile();
		// In the editor the per-project default is in Prefs/Editor, apart from the player's: controls rebound
		// while testing a game are not the ones somebody plays it with.
		static void SetEditor(bool isEditor);

		static std::string MakeKey(std::string_view map, std::string_view action, uint32_t slot);

		// The override of a slot (its control path), or std::nullopt.
		static std::optional<std::string> Find(std::string_view key);
		static std::optional<InputBindingOverride> FindEntry(std::string_view key);
		static const OverrideMap& GetAll();
		// Validates the key and the paths (InputControl paths; `defaultPath` is the slot's project control, may
		// be empty), stores and saves. A file that cannot be written is a warning: the override still applies
		// for the session.
		static Result<void> Set(std::string_view key, std::string_view path, std::string_view defaultPath = {});
		// Removes the overrides whose key starts with `prefix` ("" removes all, "Player/Jump/" one action)
		// and saves when something changed.
		static void Remove(std::string_view prefix);
		// Removes the one override with exactly this key ("Player/Jump/1" leaves "Player/Jump/10"), saving when
		// it existed.
		static void RemoveKey(std::string_view key);
		// Counts every change (and every load or reload), so readers know when to apply the overrides again.
		// Cheap: it never touches the file.
		static uint64_t GetVersion();
		// Forgets what was loaded (the next read loads the current file again).
		static void Reload();

		// Whether changes are written to the file (false after a file could not be read or came from a newer
		// engine: it is left alone).
		static bool CanSave();

		// The file format, for tests and tools. Deserialize skips invalid entries (named in `Skipped`) and fails
		// only for files that are not overrides files at all.
		struct ParsedFile
		{
			OverrideMap Entries;
			std::vector<std::string> Skipped;
		};
		static std::string Serialize(const OverrideMap& entries);
		static Result<ParsedFile> Deserialize(std::string_view yaml);
	};

}
