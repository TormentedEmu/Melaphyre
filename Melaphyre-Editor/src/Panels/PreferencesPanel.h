#pragma once

#include "Panels/EditorPanel.h"

#include <imgui.h>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace Melaphyre {

	// Preferences (Docs/Design/Editor.md §13.11): per-user settings — UI scale, play-mode tint, Scene
	// view camera behaviour, keyboard shortcuts with rebinding and conflict warnings, the external script
	// editor and network options. Changes apply at once and are saved to Preferences.yaml when the edit
	// ends. Never undoable.
	class PreferencesPanel final : public EditorPanel
	{
	public:
		explicit PreferencesPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(680.0f, 520.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(520.0f, 300.0f); }

		// Shows a section by name ("Scene View"); false for unknown names.
		bool SetSection(std::string_view name);
		// Screen rectangles of the shown section's slider fields as last drawn (UI tests): "uiScale"
		// (General), "flySpeed" and "gizmoSize" (Scene View).
		std::optional<std::pair<ImVec2, ImVec2>> GetItemRect(std::string_view control) const;
	protected:
		void OnDraw() override;
	private:
		void DrawKeys();
		void RecordItem(std::string key);
	private:
		int m_Section = 0;
		std::string m_Rebinding; // action ID waiting for a chord
		ImGuiKey m_CapturedKey = ImGuiKey_None; // the key of the chord just captured, until released
		float m_PendingUiScale = 1.0f;
		bool m_EditingUiScale = false;
		bool m_EditingAdapterPort = false;
		int m_PendingAdapterPort = 0;
		bool m_SavePending = false; // changed, written once no widget is active
		std::map<std::string, std::pair<ImVec2, ImVec2>, std::less<>> m_ItemRects;
	};

}
