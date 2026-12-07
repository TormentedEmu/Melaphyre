#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// The player's rebound controls (Docs/Design/InputActions.md §4): control paths per action slot, kept
	// for the process (every running scene reads them) and saved after every change in a YAML file in the
	// user data directory, next to the Prefs (<user data>/Prefs/<project>.input.yaml), so they survive
	// restarts. Keys are "<Map>/<Action>/<slot>" (slots count from 0). The file is the player's: an
	// unreadable or invalid one is reported once and treated as empty, never fatal.
	class InputBindingOverrides
	{
	public:
		static constexpr int FileVersion = 1;
		static constexpr size_t MaxEntries = 4096;

		// The file used from now on (tests and tools); std::nullopt restores the per-project default. The
		// overrides load lazily from the file on first use, and again after SetFile() or Reload() (the engine
		// reloads when another project becomes active).
		static void SetFile(std::optional<std::filesystem::path> file);
		static std::filesystem::path GetFile();

		static std::string MakeKey(std::string_view map, std::string_view action, uint32_t slot);

		// The override of a slot, or std::nullopt.
		static std::optional<std::string> Find(std::string_view key);
		static const std::map<std::string, std::string, std::less<>>& GetAll();
		// Validates the key and the path (an InputControl path), stores and saves. A file that cannot be
		// written is a warning: the override still applies for the session.
		static Result<void> Set(std::string_view key, std::string_view path);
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

		// The file format, for tests and tools.
		static std::string Serialize(const std::map<std::string, std::string, std::less<>>& entries);
		static Result<std::map<std::string, std::string, std::less<>>> Deserialize(std::string_view yaml);
	};

}
