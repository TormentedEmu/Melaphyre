#pragma once

#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Melaphyre {

	// Per-user editor settings (Docs/Design/Editor.md §13.11), stored in
	// <user data>/Preferences.yaml (YAML, PascalCase keys, FileVersion). Pure data plus load/save:
	// the Preferences window edits them, the editor applies changes at once (EditorUI::ApplyPreferences)
	// and saves them when an edit ends. Never undoable.
	struct EditorPreferences
	{
		static constexpr int CurrentFileVersion = 1;
		static constexpr size_t MaxRecentProjects = 10;

		// General
		float UiScale = 1.0f; // multiplies the monitor's content scale, 0.75 to 2
		bool FocusGameViewOnPlay = true;
		bool ClearConsoleOnPlay = false;
		std::vector<std::string> RecentProjects; // most recent first, absolute UTF-8 paths

		// Colours
		glm::vec3 PlayModeTint = glm::vec3(0.8f);

		// Scene view
		// The Scene camera's fly speed in projects opened for the first time (each project then keeps
		// its own in EditorState.yaml); changing it also sets the current camera's.
		float FlySpeed = 1.0f;
		bool InvertY = false;
		bool ZoomToCursor = true;
		float GizmoSize = 1.0f; // 0.5 to 2

		// Keys: action ID -> chords ("Ctrl+Shift+Z"); actions not listed keep their defaults.
		std::map<std::string, std::vector<std::string>> Shortcuts;

		// External tools: {file} and {line} are replaced. An empty command opens scripts with the
		// system's default program.
		std::string ScriptEditorCommand = "code";
		std::string ScriptEditorArguments = "-g {file}:{line}";

		// Network
		bool PolyHavenEnabled = true;

		// Remote control: the status bar pulses after remote commands and lists the last ones.
		bool ShowRemoteActivity = true;

		// Lua debugger: the Debug Adapter Protocol server for VS Code (127.0.0.1 only; off by default,
		// because a client's evaluate runs any Lua in the game).
		bool LuaDebugAdapterEnabled = false;
		uint16_t LuaDebugAdapterPort = 4711;

		// Moves a project to the front of the recent list (deduplicated, capped).
		void AddRecentProject(const std::string& path);
		void RemoveRecentProject(const std::string& path);

		std::string ToYaml() const;
		// Missing and unknown keys keep their defaults (files of older editors load); bad values are
		// skipped with a warning in `warnings`; a newer FileVersion or malformed YAML is an error.
		static Result<EditorPreferences> FromYaml(std::string_view yaml, std::vector<std::string>* warnings = nullptr);

		bool operator==(const EditorPreferences&) const = default;

		// <user data>/Preferences.yaml; empty when the user data folder is unknown.
		static std::filesystem::path GetDefaultFile();
		// Defaults when the file is missing; errors and warnings are logged, defaults used.
		static EditorPreferences Load(const std::filesystem::path& file);
		Result<void> Save(const std::filesystem::path& file) const;
	};

}
