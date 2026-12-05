#include "EditorPanel.h"

#include <imgui_internal.h>
#include <spdlog/fmt/fmt.h>

#include <utility>

namespace Melaphyre {

	EditorPanel::EditorPanel(EditorUI& ui, std::string id, std::string title, const char* icon, bool openByDefault)
		: m_UI(ui), m_ID(std::move(id)), m_Title(std::move(title)), m_Icon(icon), m_Open(openByDefault), m_OpenByDefault(openByDefault)
	{
		m_WindowName = fmt::format("{}  {}###{}", m_Icon ? m_Icon : "", m_Title, m_ID);
	}

	void EditorPanel::Focus()
	{
		m_Open = true;
		m_FocusRequested = true;
	}

	void EditorPanel::Draw()
	{
		m_Visible = false;
		m_Focused = false;
		if (!m_Open)
		{
			OnNotDrawn();
			return;
		}
		// Focusing a window closes open modal popups (the unsaved-changes prompt, the file dialog): the
		// request waits until none is open.
		if (m_FocusRequested && !ImGui::GetTopMostPopupModal())
		{
			ImGui::SetNextWindowFocus();
			m_FocusRequested = false;
		}
		ImGuiWindowFlags flags = GetWindowFlags();
		if (IsUnsaved())
			flags |= ImGuiWindowFlags_UnsavedDocument;
		if (!HasPadding())
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const bool expanded = ImGui::Begin(m_WindowName.c_str(), &m_Open, flags);
		if (!HasPadding())
			ImGui::PopStyleVar();
		if (expanded)
		{
			m_Visible = true;
			m_Focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
			OnDraw();
		}
		ImGui::End();
		if (!expanded)
			OnNotDrawn();
	}

}
