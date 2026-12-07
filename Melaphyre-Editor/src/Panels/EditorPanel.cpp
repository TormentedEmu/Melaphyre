#include "EditorPanel.h"

#include "UI/EditorUI.h"
#include "UI/LayoutManager.h"

#include "Melaphyre/Debug/Profiler.h"

#include <imgui_internal.h>
#include <spdlog/fmt/fmt.h>

#include <cfloat>
#include <utility>

namespace Melaphyre {

	EditorPanel::EditorPanel(EditorUI& ui, std::string id, std::string title, const char* icon, bool openByDefault)
		: m_UI(ui), m_ID(std::move(id)), m_Title(std::move(title)), m_Icon(icon), m_Open(openByDefault), m_OpenByDefault(openByDefault)
	{
		m_WindowName = fmt::format("{}  {}###{}", m_Icon ? m_Icon : "", m_Title, m_ID);
		// The profiler shows each panel's drawing under its title (with editor detail on).
		m_ProfileScope = Profiler::RegisterScope(fmt::format("{} Panel", m_Title), ProfileCategory::Editor);
	}

	void EditorPanel::Focus()
	{
		m_Open = true;
		m_FocusRequested = true;
	}

	void EditorPanel::PrepareFloatingWindow()
	{
		const ImVec2 size = GetDefaultFloatingSize();
		if (size.x <= 0.0f || size.y <= 0.0f)
			return;
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		// Only a window ImGui knows nothing about takes the default place: once it was shown, the layout
		// ini keeps where the user put it. (Checked here rather than left to ImGuiCond_FirstUseEver, so a
		// cascade slot is taken once, not every frame.)
		const ImGuiID id = ImHashStr(m_WindowName.c_str());
		if (!ImGui::FindWindowByID(id) && !ImGui::FindWindowSettingsByID(id))
		{
			const FloatingWindowRect rect = LayoutManager::GetCascadeRect(viewport->WorkPos, viewport->WorkSize, size * scale, m_UI.TakeCascadeSlot(), ImGui::GetFrameHeight() * 2.0f);
			ImGui::SetNextWindowPos(rect.Position, ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowSize(rect.Size, ImGuiCond_FirstUseEver);
		}
		// ImGui drops the constraint while the window is docked.
		ImGui::SetNextWindowSizeConstraints(ImMin(GetMinimumFloatingSize() * scale, viewport->WorkSize), ImVec2(FLT_MAX, FLT_MAX));
	}

	void EditorPanel::Draw()
	{
		const ProfileScope scope(m_ProfileScope);
		m_Visible = false;
		m_Focused = false;
		if (!m_Open)
		{
			m_Floating = false;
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
		PrepareFloatingWindow();
		if (!HasPadding())
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const bool expanded = ImGui::Begin(m_WindowName.c_str(), &m_Open, flags);
		if (!HasPadding())
			ImGui::PopStyleVar();
		m_Floating = !ImGui::IsWindowDocked();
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
