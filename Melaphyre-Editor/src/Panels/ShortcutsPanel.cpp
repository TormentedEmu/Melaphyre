#include "ShortcutsPanel.h"

#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Widgets.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>

namespace Melaphyre {

	namespace {

		std::string ScopeNames(uint32_t scopes)
		{
			static constexpr std::pair<ShortcutScope, const char*> Names[] = { { ShortcutScope::Global, "Global" }, { ShortcutScope::SceneView, "Scene" }, { ShortcutScope::GameView, "Game" }, { ShortcutScope::Hierarchy, "Hierarchy" },
				{ ShortcutScope::Project, "Project" }, { ShortcutScope::Inspector, "Inspector" }, { ShortcutScope::Console, "Console" } };
			std::string text;
			for (const auto& [scope, name] : Names)
			{
				if (scopes & static_cast<uint32_t>(scope))
					text += (text.empty() ? "" : ", ") + std::string(name);
			}
			return text;
		}

		bool Contains(std::string_view text, std::string_view fragment)
		{
			auto equal = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
			return std::search(text.begin(), text.end(), fragment.begin(), fragment.end(), equal) != text.end();
		}

	}

	ShortcutsPanel::ShortcutsPanel(EditorUI& ui)
		: EditorPanel(ui, "Shortcuts", "Keyboard Shortcuts", Icons::Keyboard, false)
	{
	}

	void ShortcutsPanel::OnDraw()
	{
		Widgets::SearchField("filter", m_Filter, "Search shortcuts");
		if (!ImGui::BeginTable("shortcuts", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
			return;
		ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 3.0f);
		ImGui::TableSetupColumn("Shortcut", ImGuiTableColumnFlags_WidthStretch, 2.0f);
		ImGui::TableSetupColumn("Where", ImGuiTableColumnFlags_WidthStretch, 2.0f);
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableHeadersRow();
		const ShortcutRegistry& shortcuts = GetUI().GetShortcuts();
		for (const ShortcutAction& action : shortcuts.GetActions())
		{
			std::string chords;
			for (ImGuiKeyChord chord : shortcuts.GetChords(action.ID))
				chords += (chords.empty() ? "" : ", ") + ShortcutRegistry::FormatChord(chord);
			if (!m_Filter.empty() && !Contains(action.DisplayName, m_Filter) && !Contains(chords, m_Filter))
				continue;
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(action.DisplayName.c_str());
			ImGui::TableSetColumnIndex(1);
			ImGui::TextUnformatted(chords.empty() ? "-" : chords.c_str());
			ImGui::TableSetColumnIndex(2);
			ImGui::TextDisabled("%s", ScopeNames(action.Scopes).c_str());
		}
		ImGui::EndTable();
	}

}
