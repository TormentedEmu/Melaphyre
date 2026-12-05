#pragma once

#include <imgui.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// Where a shortcut is active (Docs/Design/Editor.md §17): Global everywhere, the others while that
	// panel (or one of its child windows) has focus.
	enum class ShortcutScope : uint32_t
	{
		Global = 1u << 0,
		SceneView = 1u << 1,
		GameView = 1u << 2,
		Hierarchy = 1u << 3,
		Project = 1u << 4,
		Inspector = 1u << 5,
		Console = 1u << 6
	};

	constexpr uint32_t operator|(ShortcutScope left, ShortcutScope right)
	{
		return static_cast<uint32_t>(left) | static_cast<uint32_t>(right);
	}

	constexpr uint32_t operator|(uint32_t left, ShortcutScope right)
	{
		return left | static_cast<uint32_t>(right);
	}

	struct ShortcutAction
	{
		std::string ID;          // "Edit/Undo"
		std::string DisplayName; // "Undo"
		uint32_t Scopes = static_cast<uint32_t>(ShortcutScope::Global);
		std::vector<ImGuiKeyChord> Defaults; // several chords allowed (Ctrl+Y and Ctrl+Shift+Z)
		bool Repeat = false;
		// Global actions that also work while a panel has focus that handles the same keys (Play over
		// the Game view).
		bool OverFocused = false;
		std::function<void()> Invoke;
	};

	struct ShortcutConflict
	{
		std::string First;
		std::string Second;
		ImGuiKeyChord Chord = 0;
	};

	// Named keyboard shortcuts with defaults, user rebinding (Preferences), menu labels and ImGui
	// routing: Global actions use ImGuiInputFlags_RouteGlobal, panel scopes RouteFocused inside the
	// panel's window, so an active text field keeps its own keys. Chords are saved with our own key names
	// ("Ctrl+Shift+Z"), never ImGui::GetKeyName(). Main thread only.
	class ShortcutRegistry
	{
	public:
		void Register(ShortcutAction action);
		const ShortcutAction* Find(std::string_view id) const;
		const std::vector<ShortcutAction>& GetActions() const { return m_Actions; }

		// The chords in effect for an action: the user's, else the defaults.
		const std::vector<ImGuiKeyChord>& GetChords(std::string_view id) const;
		// Replaces an action's chords (an empty list removes every chord); false for unknown IDs.
		bool SetChords(std::string_view id, std::vector<ImGuiKeyChord> chords);
		void ResetToDefaults();
		// The user's chords as text, for the preferences file (only actions that differ from defaults).
		std::map<std::string, std::vector<std::string>> SaveOverrides() const;
		// Applies saved chords; unknown actions and unparsable chords are skipped (returned as warnings).
		// An action whose saved chords are all unparsable keeps its defaults; an empty list clears it.
		std::vector<std::string> LoadOverrides(const std::map<std::string, std::vector<std::string>>& overrides);

		// Runs the Global actions whose chord was pressed this frame (once per frame, outside panels).
		void ProcessGlobal();
		// Runs the scope's actions; call inside the panel's Begin/End.
		void ProcessScope(ShortcutScope scope);

		// "Ctrl+S" for menus (the first chord); empty when the action has none.
		std::string GetLabel(std::string_view id) const;

		// Overlapping scopes that share a chord.
		std::vector<ShortcutConflict> FindConflicts() const;

		// "Ctrl+Shift+Z" -> chord; nullopt for unknown keys or a missing key. Case-insensitive; "Cmd" and
		// "Ctrl" both mean ImGuiMod_Ctrl (Cmd on macOS through io.ConfigMacOSXBehaviors).
		static std::optional<ImGuiKeyChord> ParseChord(std::string_view text);
		// The saved form ("Ctrl+Shift+Z"); `macDisplay` writes "Cmd" and "Option" for menus on macOS.
		static std::string FormatChord(ImGuiKeyChord chord, bool macDisplay = false);
		// Whether a key can be a chord's key: every keyboard key with a saved name (FormatChord and
		// ParseChord round-trip it); not the modifier keys, the mouse or gamepads.
		static bool IsBindableKey(ImGuiKey key);
	private:
		void Run(const ShortcutAction& action, ImGuiInputFlags flags);
	private:
		std::vector<ShortcutAction> m_Actions;
		std::map<std::string, std::vector<ImGuiKeyChord>, std::less<>> m_Overrides;
	};

}
