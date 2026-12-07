#include "ConsolePanel.h"

#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/Log.h"

#include <imgui_stdlib.h>
#include <spdlog/details/os.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <string>

namespace Melaphyre {

	namespace {

		const char* LevelIcon(LogLevel level)
		{
			switch (level)
			{
				case LogLevel::Warning: return Icons::Warning;
				case LogLevel::Error:
				case LogLevel::Critical: return Icons::Error;
				default: return Icons::Info;
			}
		}

		const ImVec4& LevelColor(LogLevel level)
		{
			switch (level)
			{
				case LogLevel::Warning: return Theme::Warning;
				case LogLevel::Error:
				case LogLevel::Critical: return Theme::Error;
				default: return Theme::Info;
			}
		}

		std::string FormatTime(std::chrono::system_clock::time_point time)
		{
			// spdlog's portable localtime (the same clock the log files use).
			const std::tm local = spdlog::details::os::localtime(std::chrono::system_clock::to_time_t(time));
			return fmt::format("{:02}:{:02}:{:02}", local.tm_hour, local.tm_min, local.tm_sec);
		}

		// A level toggle with its count: "<icon> 12".
		bool LevelToggle(const char* id, const char* icon, const ImVec4& color, uint32_t count, bool& enabled)
		{
			ImGui::PushID(id);
			const std::string label = fmt::format("{} {}", icon, count > 999 ? std::string("999+") : std::to_string(count));
			ImGui::PushStyleColor(ImGuiCol_Text, enabled ? color : Theme::TextDisabled);
			const bool pressed = Widgets::ToolbarButton(label.c_str(), enabled);
			ImGui::PopStyleColor();
			if (pressed)
				enabled = !enabled;
			ImGui::PopID();
			return pressed;
		}

	}

	ConsolePanel::ConsolePanel(EditorUI& ui)
		: EditorPanel(ui, "Console", "Console", Icons::Console)
	{
	}

	bool ConsolePanel::Poll()
	{
		const Ref<LogBuffer>& buffer = Log::GetBuffer();
		if (!buffer)
			return false;
		return m_Model.Poll(*buffer).Errors > 0;
	}

	void ConsolePanel::Clear()
	{
		m_Model.Clear();
		m_SelectedSequence = 0;
	}

	void ConsolePanel::OnDraw()
	{
		// The toggles edit the view state directly: it is loaded with the project (after this panel was
		// made) and saved with it.
		EditorState& state = GetUI().GetState();
		const float scale = ImGui::GetStyle().FontScaleDpi;
		Widgets::BeginPanelToolbar("toolbar", Theme::PanelToolbarHeight * scale);
		if (Widgets::ToolbarButton("Clear"))
			Clear();
		ImGui::SameLine();
		if (Widgets::ToolbarButton("Collapse", state.ConsoleCollapse, "Group identical messages"))
			state.ConsoleCollapse = !state.ConsoleCollapse;
		ImGui::SameLine();
		bool clearOnPlay = GetUI().GetPreferences().ClearConsoleOnPlay;
		if (Widgets::ToolbarButton("Clear on Play", clearOnPlay))
		{
			GetUI().GetPreferences().ClearConsoleOnPlay = !clearOnPlay;
			GetUI().SavePreferences();
		}
		ImGui::SameLine();
		if (Widgets::ToolbarButton("Error Pause", state.ConsoleErrorPause, "Pause play mode when an error is logged"))
			state.ConsoleErrorPause = !state.ConsoleErrorPause;
		ImGui::SameLine();
		const float togglesWidth = 190.0f * scale;
		Widgets::SearchField("search", m_Filter.Search, "Search", std::max(ImGui::GetContentRegionAvail().x - togglesWidth, 80.0f));
		ImGui::SameLine();
		LevelToggle("info", Icons::Info, Theme::Info, m_Model.GetInfoCount(), state.ConsoleShowInfo);
		ImGui::SameLine(0.0f, 2.0f);
		LevelToggle("warnings", Icons::Warning, Theme::Warning, m_Model.GetWarningCount(), state.ConsoleShowWarnings);
		ImGui::SameLine(0.0f, 2.0f);
		LevelToggle("errors", Icons::Error, Theme::Error, m_Model.GetErrorCount(), state.ConsoleShowErrors);
		Widgets::EndPanelToolbar();
		m_Filter.Collapse = state.ConsoleCollapse;
		m_Filter.Info = state.ConsoleShowInfo;
		m_Filter.Warnings = state.ConsoleShowWarnings;
		m_Filter.Errors = state.ConsoleShowErrors;

		const std::vector<ConsoleRow>& rows = m_Model.GetRows(m_Filter);
		const float details = m_SelectedSequence != 0 ? m_DetailsHeight * scale : 0.0f;
		ImGui::PushFont(GetUI().GetFonts().Mono, 0.0f);
		ImGui::BeginChild("rows", ImVec2(0.0f, -details), ImGuiChildFlags_None);
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(rows.size()));
		while (clipper.Step())
		{
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
				DrawRow(rows[static_cast<size_t>(i)], static_cast<size_t>(i));
		}
		if (rows.empty())
			Widgets::EmptyState(Icons::Console, m_Model.GetEntries().empty() ? "No messages" : "No message matches the filters");
		// Stay at the bottom while new messages arrive, unless the user scrolled up.
		if (rows.size() != m_LastRowCount && m_AutoScroll)
			ImGui::SetScrollHereY(1.0f);
		m_AutoScroll = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;
		m_LastRowCount = rows.size();
		ImGui::EndChild();
		ImGui::PopFont();

		// Details of the selected entry: selectable text and its file:line link.
		if (m_SelectedSequence != 0)
		{
			const ConsoleEntry* entry = nullptr;
			for (const ConsoleEntry& candidate : m_Model.GetEntries())
			{
				if (candidate.Sequence == m_SelectedSequence)
					entry = &candidate;
			}
			if (!entry)
			{
				m_SelectedSequence = 0;
				return;
			}
			ImGui::InvisibleButton("splitter", ImVec2(ImGui::GetContentRegionAvail().x, 4.0f * scale));
			if (ImGui::IsItemActive())
				m_DetailsHeight = std::clamp(m_DetailsHeight - ImGui::GetIO().MouseDelta.y / scale, 40.0f, 600.0f);
			if (ImGui::IsItemHovered() || ImGui::IsItemActive())
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
			std::string text = entry->Message;
			if (entry->Location)
			{
				if (ImGui::TextLink(fmt::format("{}:{}", entry->Location->File, entry->Location->Line).c_str()))
					GetUI().OpenScriptEditor(AssetPath::ToAbsolute(GetUI().GetEditor().GetProjectDirectory(), entry->Location->File), entry->Location->Line);
			}
			ImGui::PushFont(GetUI().GetFonts().Mono, 0.0f);
			ImGui::InputTextMultiline("##details", &text, ImVec2(-FLT_MIN, -FLT_MIN), ImGuiInputTextFlags_ReadOnly);
			ImGui::PopFont();
		}

		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C) && !ImGui::GetIO().WantTextInput)
		{
			for (const ConsoleEntry& entry : m_Model.GetEntries())
			{
				if (entry.Sequence == m_SelectedSequence)
					ImGui::SetClipboardText(entry.Message.c_str());
			}
		}
	}

	void ConsolePanel::DrawRow(const ConsoleRow& row, size_t index)
	{
		const ConsoleEntry& entry = m_Model.GetEntries()[row.Entry];
		ImGui::PushID(static_cast<int>(index));
		const bool selected = entry.Sequence == m_SelectedSequence;
		const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		ImGui::PushStyleColor(ImGuiCol_Header, focused ? Theme::Selection : Theme::SelectionInactive);
		if (index % 2 == 1)
		{
			const ImVec2 min = ImGui::GetCursorScreenPos();
			ImGui::GetWindowDrawList()->AddRectFilled(min, ImVec2(min.x + ImGui::GetContentRegionAvail().x, min.y + ImGui::GetTextLineHeightWithSpacing()), IM_COL32(255, 255, 255, 6));
		}
		if (ImGui::Selectable("##entry", selected, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
		{
			m_SelectedSequence = entry.Sequence;
			// A double-click shows a Lua line in the Debugger (its link in the details opens the script
			// editor); other files (C# errors) open in the script editor.
			if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && entry.Location)
				GetUI().OpenSourceLocation(entry.Location->File, entry.Location->Line);
		}
		ImGui::PopStyleColor();
		ImGui::SameLine(ImGui::GetStyle().ItemSpacing.x);
		ImGui::TextColored(LevelColor(entry.Level), "%s", LevelIcon(entry.Level));
		ImGui::SameLine();
		ImGui::TextDisabled("%s", FormatTime(entry.Time).c_str());
		ImGui::SameLine();
		// The first line of the message.
		const size_t newline = entry.Message.find('\n');
		const std::string first = newline == std::string::npos ? entry.Message : entry.Message.substr(0, newline) + " ...";
		const float badge = row.Count > 1 ? ImGui::CalcTextSize("9999").x + 12.0f : 0.0f;
		ImGui::PushStyleColor(ImGuiCol_Text, entry.Level >= LogLevel::Warning ? LevelColor(entry.Level) : Theme::Text);
		Widgets::ClippedText(first, ImGui::GetContentRegionAvail().x - badge);
		ImGui::PopStyleColor();
		if (row.Count > 1)
		{
			ImGui::SameLine(ImGui::GetWindowWidth() - badge - ImGui::GetStyle().WindowPadding.x - ImGui::GetStyle().ScrollbarSize);
			const std::string count = std::to_string(row.Count);
			const ImVec2 position = ImGui::GetCursorScreenPos();
			const ImVec2 size = ImGui::CalcTextSize(count.c_str());
			ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(position.x - 4.0f, position.y), ImVec2(position.x + size.x + 4.0f, position.y + size.y), Theme::ToU32(Theme::ButtonBg), size.y * 0.5f);
			ImGui::TextUnformatted(count.c_str());
		}
		ImGui::PopID();
	}

}
