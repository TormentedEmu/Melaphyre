#include "PreferencesPanel.h"

#include "Editor/EditorContext.h"
#include "Editor/EditorDebugger.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"
#include "Viewport/EditorCamera.h"

#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr const char* Sections[] = { "General", "Colors", "Scene View", "Keys", "External Tools", "Network" };

		// The chord being pressed now: modifiers plus one key with a saved name (so the chord survives
		// Preferences.yaml); 0 while only modifiers, or keys that cannot be bound (gamepad), are down.
		ImGuiKeyChord CapturePressedChord()
		{
			const ImGuiIO& io = ImGui::GetIO();
			for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; key++)
			{
				const ImGuiKey imguiKey = static_cast<ImGuiKey>(key);
				if (!ShortcutRegistry::IsBindableKey(imguiKey))
					continue;
				if (ImGui::IsKeyPressed(imguiKey, false))
				{
					ImGuiKeyChord chord = key;
					if (io.KeyCtrl)
						chord |= ImGuiMod_Ctrl;
					if (io.KeyShift)
						chord |= ImGuiMod_Shift;
					if (io.KeyAlt)
						chord |= ImGuiMod_Alt;
					if (io.KeySuper)
						chord |= ImGuiMod_Super;
					return chord;
				}
			}
			return 0;
		}

	}

	PreferencesPanel::PreferencesPanel(EditorUI& ui)
		: EditorPanel(ui, "Preferences", "Preferences", Icons::Sliders, false)
	{
	}

	bool PreferencesPanel::SetSection(std::string_view name)
	{
		for (int i = 0; i < static_cast<int>(std::size(Sections)); i++)
		{
			if (name == Sections[i])
			{
				m_Section = i;
				return true;
			}
		}
		return false;
	}

	std::optional<std::pair<ImVec2, ImVec2>> PreferencesPanel::GetItemRect(std::string_view control) const
	{
		const auto it = m_ItemRects.find(control);
		if (it == m_ItemRects.end())
			return std::nullopt;
		return it->second;
	}

	void PreferencesPanel::RecordItem(std::string key)
	{
		m_ItemRects[std::move(key)] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
	}

	void PreferencesPanel::OnDraw()
	{
		m_ItemRects.clear(); // only the shown section's controls
		EditorPreferences& preferences = GetUI().GetPreferences();
		const EditorPreferences before = preferences;
		const float scale = ImGui::GetStyle().FontScaleDpi;
		ImGui::BeginChild("sections", ImVec2(150.0f * scale, 0.0f), ImGuiChildFlags_Borders);
		for (int i = 0; i < static_cast<int>(std::size(Sections)); i++)
		{
			if (ImGui::Selectable(Sections[i], m_Section == i))
				m_Section = i;
		}
		ImGui::EndChild();
		ImGui::SameLine();
		ImGui::BeginChild("page");
		ImGui::PushFont(GetUI().GetFonts().SemiBold, ImGui::GetStyle().FontSizeBase * 1.15f);
		ImGui::TextUnformatted(Sections[m_Section]);
		ImGui::PopFont();
		Widgets::Divider();
		ImGui::Spacing();

		if (m_Section == 3)
		{
			DrawKeys();
		}
		else if (Widgets::BeginProperties("preferences"))
		{
			switch (m_Section)
			{
				case 0:
				{
					Widgets::PropertyLabel("UI Scale", "Multiplies the monitor's display scale");
					// Applied on release: restyling while dragging would move the slider under the mouse.
					float uiScale = m_EditingUiScale ? m_PendingUiScale : preferences.UiScale;
					Widgets::SliderField("##uiscale", &uiScale, 0.75f, 2.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
					RecordItem("uiScale");
					m_EditingUiScale = ImGui::IsItemActive();
					m_PendingUiScale = uiScale;
					if (ImGui::IsItemDeactivatedAfterEdit())
						preferences.UiScale = uiScale;
					Widgets::PropertyLabel("Focus Game View on Play");
					ImGui::Checkbox("##focusgame", &preferences.FocusGameViewOnPlay);
					Widgets::PropertyLabel("Clear Console on Play");
					ImGui::Checkbox("##clearconsole", &preferences.ClearConsoleOnPlay);
					break;
				}
				case 1:
				{
					Widgets::PropertyLabel("Play Mode Tint", "Multiplies the editor's colours while playing");
					ImGui::ColorEdit3("##tint", &preferences.PlayModeTint.x, ImGuiColorEditFlags_Float);
					break;
				}
				case 2:
				{
					Widgets::PropertyLabel("Fly Speed", "The Scene camera's fly speed now and in projects opened for the first time (RMB + wheel changes it per project)");
					// The camera's whole range (the wheel reaches it too), which Preferences.yaml also accepts.
					Widgets::SliderField("##fly", &preferences.FlySpeed, EditorCamera::MinFlySpeed, EditorCamera::MaxFlySpeed, "%.2f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
					RecordItem("flySpeed");
					Widgets::PropertyLabel("Invert Y");
					ImGui::Checkbox("##inverty", &preferences.InvertY);
					Widgets::PropertyLabel("Zoom to Cursor", "The mouse wheel zooms towards the point under the cursor");
					ImGui::Checkbox("##zoomcursor", &preferences.ZoomToCursor);
					Widgets::PropertyLabel("Gizmo Size");
					Widgets::SliderField("##gizmo", &preferences.GizmoSize, 0.5f, 2.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
					RecordItem("gizmoSize");
					break;
				}
				case 4:
				{
					Widgets::PropertyLabel("Script Editor", "The program that opens scripts: a name found on PATH or a full path; empty uses the system's default program");
					ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
					ImGui::InputText("##editor", &preferences.ScriptEditorCommand);
					Widgets::PropertyLabel("Arguments", "{file} and {line} are replaced");
					ImGui::InputText("##arguments", &preferences.ScriptEditorArguments);
					ImGui::PopItemFlag();
					break;
				}
				default:
				{
					Widgets::PropertyLabel("Poly Haven Browser", "Download HDRIs from polyhaven.com");
					ImGui::Checkbox("##polyhaven", &preferences.PolyHavenEnabled);
					Widgets::PropertyLabel("Show Remote Activity", "The status bar's remote control icon pulses after remote commands and lists the last ones");
					ImGui::Checkbox("##remote", &preferences.ShowRemoteActivity);
					Widgets::PropertyLabel("Lua Debug Adapter", "Lets VS Code (or another Debug Adapter Protocol client) attach to the Lua debugger on 127.0.0.1. A client can run any Lua in the game: use it on your own machine only.");
					ImGui::Checkbox("##dap", &preferences.LuaDebugAdapterEnabled);
					Widgets::PropertyLabel("Debug Adapter Port", "The TCP port on 127.0.0.1; 0 picks a free one (applied when the edit ends)");
					// Applied on release: every keystroke would restart the server.
					int port = m_EditingAdapterPort ? m_PendingAdapterPort : static_cast<int>(preferences.LuaDebugAdapterPort);
					ImGui::InputInt("##dapport", &port, 0, 0);
					if (const EditorDebugger& debugger = GetUI().GetEditor().GetDebugger(); debugger.IsAdapterRunning())
						ImGui::SetItemTooltip("Listening on 127.0.0.1:%u", static_cast<unsigned>(debugger.GetAdapterPort()));
					m_EditingAdapterPort = ImGui::IsItemActive();
					m_PendingAdapterPort = port;
					if (ImGui::IsItemDeactivatedAfterEdit())
						preferences.LuaDebugAdapterPort = static_cast<uint16_t>(std::clamp(port, 0, 65535));
					break;
				}
			}
			Widgets::EndProperties();
		}
		ImGui::EndChild();

		// Changes apply at once (a tint drag shows live); the file is written when the edit ends, not on
		// every frame of a drag.
		if (preferences != before)
		{
			GetUI().ApplyPreferences(before);
			m_SavePending = true;
		}
		if (m_SavePending && !ImGui::IsAnyItemActive())
		{
			GetUI().SavePreferences();
			m_SavePending = false;
		}
	}

	void PreferencesPanel::DrawKeys()
	{
		ShortcutRegistry& shortcuts = GetUI().GetShortcuts();
		const std::vector<ShortcutConflict> conflicts = shortcuts.FindConflicts();
		if (!conflicts.empty())
		{
			for (const ShortcutConflict& conflict : conflicts)
				ImGui::TextColored(Theme::Warning, "%s %s and %s share %s", Icons::Warning, conflict.First.c_str(), conflict.Second.c_str(), ShortcutRegistry::FormatChord(conflict.Chord).c_str());
		}
		if (ImGui::Button("Reset to Defaults"))
		{
			shortcuts.ResetToDefaults();
			GetUI().GetPreferences().Shortcuts.clear();
			GetUI().SavePreferences();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Click a shortcut, then press the new keys (Escape cancels, Backspace clears).");

		// A chord being captured. Only a bare Escape cancels and a bare Backspace clears: with modifiers
		// they are chords like any other (Ctrl+Backspace).
		const bool bare = ImGui::GetIO().KeyMods == ImGuiMod_None;
		if (!m_Rebinding.empty())
		{
			if (bare && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
			{
				m_Rebinding.clear();
				m_CapturedKey = ImGuiKey_Escape;
			}
			else if (bare && ImGui::IsKeyPressed(ImGuiKey_Backspace, false))
			{
				shortcuts.SetChords(m_Rebinding, {});
				GetUI().GetPreferences().Shortcuts = shortcuts.SaveOverrides();
				GetUI().SavePreferences();
				m_Rebinding.clear();
				m_CapturedKey = ImGuiKey_Backspace;
			}
			else if (const ImGuiKeyChord chord = CapturePressedChord(); chord != 0)
			{
				shortcuts.SetChords(m_Rebinding, { chord });
				GetUI().GetPreferences().Shortcuts = shortcuts.SaveOverrides();
				GetUI().SavePreferences();
				m_Rebinding.clear();
				m_CapturedKey = static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_);
			}
		}
		// The keys pressed for a new chord must not also run the editor's shortcuts, also while they stay
		// held after the capture (key repeat would run a just-bound Ctrl+Z as Undo).
		if (m_CapturedKey != ImGuiKey_None && !ImGui::IsKeyDown(m_CapturedKey))
			m_CapturedKey = ImGuiKey_None;
		if (!m_Rebinding.empty() || m_CapturedKey != ImGuiKey_None)
			GetUI().SuspendGlobalShortcuts();

		if (!ImGui::BeginTable("keys", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV))
			return;
		ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Shortcut", ImGuiTableColumnFlags_WidthFixed, 180.0f * ImGui::GetStyle().FontScaleDpi);
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableHeadersRow();
		for (const ShortcutAction& action : shortcuts.GetActions())
		{
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(action.DisplayName.c_str());
			ImGui::SetItemTooltip("%s", action.ID.c_str());
			ImGui::TableSetColumnIndex(1);
			ImGui::PushID(action.ID.c_str());
			std::string label;
			if (m_Rebinding == action.ID)
				label = "Press keys...";
			else
			{
				for (ImGuiKeyChord chord : shortcuts.GetChords(action.ID))
					label += (label.empty() ? "" : ", ") + ShortcutRegistry::FormatChord(chord);
				if (label.empty())
					label = "(none)";
			}
			if (ImGui::Button(label.c_str(), ImVec2(-FLT_MIN, 0.0f)))
			{
				m_Rebinding = action.ID;
				GetUI().SuspendGlobalShortcuts();
			}
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

}
