#include "ShortcutRegistry.h"

#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Core/PlatformDetection.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cctype>

namespace Melaphyre {

	namespace {

		struct KeyName
		{
			ImGuiKey Key;
			std::string_view Name;
		};

		// Our own key names (persisted); ImGui's names are for debugging only. With A-Z, 0-9 and F1-F24
		// they name every keyboard key except the modifiers.
		constexpr KeyName NamedKeys[] = {
			{ ImGuiKey_Tab, "Tab" },
			{ ImGuiKey_LeftArrow, "Left" },
			{ ImGuiKey_RightArrow, "Right" },
			{ ImGuiKey_UpArrow, "Up" },
			{ ImGuiKey_DownArrow, "Down" },
			{ ImGuiKey_PageUp, "PageUp" },
			{ ImGuiKey_PageDown, "PageDown" },
			{ ImGuiKey_Home, "Home" },
			{ ImGuiKey_End, "End" },
			{ ImGuiKey_Insert, "Insert" },
			{ ImGuiKey_Delete, "Delete" },
			{ ImGuiKey_Backspace, "Backspace" },
			{ ImGuiKey_Space, "Space" },
			{ ImGuiKey_Enter, "Enter" },
			{ ImGuiKey_Escape, "Escape" },
			{ ImGuiKey_Menu, "Menu" },
			{ ImGuiKey_Apostrophe, "'" },
			{ ImGuiKey_Comma, "," },
			{ ImGuiKey_Minus, "-" },
			{ ImGuiKey_Period, "." },
			{ ImGuiKey_Slash, "/" },
			{ ImGuiKey_Semicolon, ";" },
			{ ImGuiKey_Equal, "=" },
			{ ImGuiKey_LeftBracket, "[" },
			{ ImGuiKey_Backslash, "\\" },
			{ ImGuiKey_RightBracket, "]" },
			{ ImGuiKey_GraveAccent, "`" },
			{ ImGuiKey_CapsLock, "CapsLock" },
			{ ImGuiKey_ScrollLock, "ScrollLock" },
			{ ImGuiKey_NumLock, "NumLock" },
			{ ImGuiKey_PrintScreen, "PrintScreen" },
			{ ImGuiKey_Pause, "Pause" },
			{ ImGuiKey_Keypad0, "Num0" },
			{ ImGuiKey_Keypad1, "Num1" },
			{ ImGuiKey_Keypad2, "Num2" },
			{ ImGuiKey_Keypad3, "Num3" },
			{ ImGuiKey_Keypad4, "Num4" },
			{ ImGuiKey_Keypad5, "Num5" },
			{ ImGuiKey_Keypad6, "Num6" },
			{ ImGuiKey_Keypad7, "Num7" },
			{ ImGuiKey_Keypad8, "Num8" },
			{ ImGuiKey_Keypad9, "Num9" },
			{ ImGuiKey_KeypadDecimal, "NumDecimal" },
			{ ImGuiKey_KeypadDivide, "NumDivide" },
			{ ImGuiKey_KeypadMultiply, "NumMultiply" },
			{ ImGuiKey_KeypadSubtract, "NumSubtract" },
			{ ImGuiKey_KeypadAdd, "NumAdd" },
			{ ImGuiKey_KeypadEnter, "NumEnter" },
			{ ImGuiKey_KeypadEqual, "NumEqual" },
			{ ImGuiKey_AppBack, "AppBack" },
			{ ImGuiKey_AppForward, "AppForward" },
			{ ImGuiKey_Oem102, "IntlBackslash" }, // the extra key next to left Shift on ISO keyboards
		};

		bool EqualsIgnoreCase(std::string_view a, std::string_view b)
		{
			return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
		}

		std::optional<ImGuiKey> ParseKey(std::string_view name)
		{
			if (name.size() == 1)
			{
				const char character = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
				if (character >= 'A' && character <= 'Z')
					return static_cast<ImGuiKey>(ImGuiKey_A + (character - 'A'));
				if (character >= '0' && character <= '9')
					return static_cast<ImGuiKey>(ImGuiKey_0 + (character - '0'));
			}
			// F1 to F24: one or two digits, no leading zero (longer runs of digits would overflow).
			if ((name.size() == 2 || name.size() == 3) && (name[0] == 'F' || name[0] == 'f') && name[1] != '0')
			{
				int number = 0;
				bool digits = true;
				for (size_t i = 1; i < name.size(); i++)
				{
					digits = digits && std::isdigit(static_cast<unsigned char>(name[i])) != 0;
					number = number * 10 + (name[i] - '0');
				}
				if (digits && number >= 1 && number <= 24)
					return static_cast<ImGuiKey>(ImGuiKey_F1 + (number - 1));
			}
			for (const KeyName& key : NamedKeys)
			{
				if (EqualsIgnoreCase(key.Name, name))
					return key.Key;
			}
			return std::nullopt;
		}

		ImGuiKeyChord ParseModifier(std::string_view name)
		{
			if (EqualsIgnoreCase(name, "Ctrl") || EqualsIgnoreCase(name, "Cmd") || EqualsIgnoreCase(name, "Control"))
				return ImGuiMod_Ctrl;
			if (EqualsIgnoreCase(name, "Shift"))
				return ImGuiMod_Shift;
			if (EqualsIgnoreCase(name, "Alt") || EqualsIgnoreCase(name, "Option"))
				return ImGuiMod_Alt;
			if (EqualsIgnoreCase(name, "Super") || EqualsIgnoreCase(name, "Win"))
				return ImGuiMod_Super;
			return 0;
		}

		std::string KeyToName(ImGuiKey key)
		{
			if (key >= ImGuiKey_A && key <= ImGuiKey_Z)
				return std::string(1, static_cast<char>('A' + (key - ImGuiKey_A)));
			if (key >= ImGuiKey_0 && key <= ImGuiKey_9)
				return std::string(1, static_cast<char>('0' + (key - ImGuiKey_0)));
			if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24)
				return fmt::format("F{}", 1 + (key - ImGuiKey_F1));
			for (const KeyName& named : NamedKeys)
			{
				if (named.Key == key)
					return std::string(named.Name);
			}
			return "?";
		}

		const std::vector<ImGuiKeyChord> s_NoChords;

	}

	void ShortcutRegistry::Register(ShortcutAction action)
	{
		MP_CORE_ASSERT(!Find(action.ID), "Shortcut action '{}' is registered twice", action.ID);
		m_Actions.push_back(std::move(action));
	}

	const ShortcutAction* ShortcutRegistry::Find(std::string_view id) const
	{
		const auto it = std::find_if(m_Actions.begin(), m_Actions.end(), [id](const ShortcutAction& action) { return action.ID == id; });
		return it != m_Actions.end() ? &*it : nullptr;
	}

	const std::vector<ImGuiKeyChord>& ShortcutRegistry::GetChords(std::string_view id) const
	{
		if (const auto it = m_Overrides.find(id); it != m_Overrides.end())
			return it->second;
		const ShortcutAction* action = Find(id);
		return action ? action->Defaults : s_NoChords;
	}

	bool ShortcutRegistry::SetChords(std::string_view id, std::vector<ImGuiKeyChord> chords)
	{
		const ShortcutAction* action = Find(id);
		if (!action)
			return false;
		if (chords == action->Defaults)
			m_Overrides.erase(std::string(id));
		else
			m_Overrides[std::string(id)] = std::move(chords);
		return true;
	}

	void ShortcutRegistry::ResetToDefaults()
	{
		m_Overrides.clear();
	}

	std::map<std::string, std::vector<std::string>> ShortcutRegistry::SaveOverrides() const
	{
		std::map<std::string, std::vector<std::string>> saved;
		for (const auto& [id, chords] : m_Overrides)
		{
			std::vector<std::string>& texts = saved[id];
			for (ImGuiKeyChord chord : chords)
				texts.push_back(FormatChord(chord));
		}
		return saved;
	}

	std::vector<std::string> ShortcutRegistry::LoadOverrides(const std::map<std::string, std::vector<std::string>>& overrides)
	{
		std::vector<std::string> warnings;
		for (const auto& [id, texts] : overrides)
		{
			if (!Find(id))
			{
				warnings.push_back(fmt::format("unknown shortcut action '{}'", id));
				continue;
			}
			std::vector<ImGuiKeyChord> chords;
			for (const std::string& text : texts)
			{
				if (std::optional<ImGuiKeyChord> chord = ParseChord(text))
					chords.push_back(*chord);
				else
					warnings.push_back(fmt::format("'{}' of '{}' is not a key chord", text, id));
			}
			// An empty list removes every chord on purpose; a list of only broken chords must not.
			if (!texts.empty() && chords.empty())
			{
				warnings.push_back(fmt::format("'{}' keeps its default keys", id));
				continue;
			}
			SetChords(id, std::move(chords));
		}
		return warnings;
	}

	bool ShortcutRegistry::IsBindableKey(ImGuiKey key)
	{
		if (key >= ImGuiKey_LeftCtrl && key <= ImGuiKey_RightSuper)
			return false; // modifiers are part of a chord, never its key
		return KeyToName(key) != "?";
	}

	void ShortcutRegistry::Run(const ShortcutAction& action, ImGuiInputFlags flags)
	{
		if (action.Repeat)
			flags |= ImGuiInputFlags_Repeat;
		for (ImGuiKeyChord chord : GetChords(action.ID))
		{
			if (ImGui::Shortcut(chord, flags))
			{
				if (action.Invoke)
					action.Invoke();
				return;
			}
		}
	}

	void ShortcutRegistry::ProcessGlobal()
	{
		for (const ShortcutAction& action : m_Actions)
		{
			if (action.Scopes & static_cast<uint32_t>(ShortcutScope::Global))
				Run(action, ImGuiInputFlags_RouteGlobal | (action.OverFocused ? ImGuiInputFlags_RouteOverFocused : 0));
		}
	}

	void ShortcutRegistry::ProcessScope(ShortcutScope scope)
	{
		for (const ShortcutAction& action : m_Actions)
		{
			if (action.Scopes & static_cast<uint32_t>(scope))
				Run(action, ImGuiInputFlags_RouteFocused);
		}
	}

	std::string ShortcutRegistry::GetLabel(std::string_view id) const
	{
		const std::vector<ImGuiKeyChord>& chords = GetChords(id);
#ifdef MP_PLATFORM_MACOS
		constexpr bool mac = true;
#else
		constexpr bool mac = false;
#endif
		return chords.empty() ? std::string() : FormatChord(chords.front(), mac);
	}

	std::vector<ShortcutConflict> ShortcutRegistry::FindConflicts() const
	{
		std::vector<ShortcutConflict> conflicts;
		for (size_t i = 0; i < m_Actions.size(); i++)
		{
			for (size_t j = i + 1; j < m_Actions.size(); j++)
			{
				const ShortcutAction& a = m_Actions[i];
				const ShortcutAction& b = m_Actions[j];
				// Global overlaps every scope.
				const bool global = ((a.Scopes | b.Scopes) & static_cast<uint32_t>(ShortcutScope::Global)) != 0;
				if (!global && (a.Scopes & b.Scopes) == 0)
					continue;
				for (ImGuiKeyChord chord : GetChords(a.ID))
				{
					const std::vector<ImGuiKeyChord>& other = GetChords(b.ID);
					if (std::find(other.begin(), other.end(), chord) != other.end())
						conflicts.push_back({ a.ID, b.ID, chord });
				}
			}
		}
		return conflicts;
	}

	std::optional<ImGuiKeyChord> ShortcutRegistry::ParseChord(std::string_view text)
	{
		ImGuiKeyChord chord = 0;
		std::optional<ImGuiKey> key;
		size_t start = 0;
		while (start <= text.size())
		{
			// "+" alone is not a key name we use, so splitting at every '+' is safe.
			const size_t plus = text.find('+', start);
			std::string_view part = text.substr(start, plus == std::string_view::npos ? std::string_view::npos : plus - start);
			while (!part.empty() && part.front() == ' ')
				part.remove_prefix(1);
			while (!part.empty() && part.back() == ' ')
				part.remove_suffix(1);
			if (part.empty())
				return std::nullopt;
			if (const ImGuiKeyChord modifier = ParseModifier(part); modifier != 0)
			{
				chord |= modifier;
			}
			else
			{
				if (key)
					return std::nullopt; // two keys
				key = ParseKey(part);
				if (!key)
					return std::nullopt;
			}
			if (plus == std::string_view::npos)
				break;
			start = plus + 1;
		}
		if (!key)
			return std::nullopt;
		return chord | *key;
	}

	std::string ShortcutRegistry::FormatChord(ImGuiKeyChord chord, bool macDisplay)
	{
		std::string text;
		if (chord & ImGuiMod_Ctrl)
			text += macDisplay ? "Cmd+" : "Ctrl+";
		if (chord & ImGuiMod_Shift)
			text += "Shift+";
		if (chord & ImGuiMod_Alt)
			text += macDisplay ? "Option+" : "Alt+";
		if (chord & ImGuiMod_Super)
			text += macDisplay ? "Ctrl+" : "Super+";
		text += KeyToName(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_));
		return text;
	}

}
