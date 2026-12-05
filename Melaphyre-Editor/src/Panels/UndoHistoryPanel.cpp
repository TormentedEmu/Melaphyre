#include "UndoHistoryPanel.h"

#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <vector>

namespace Melaphyre {

	UndoHistoryPanel::UndoHistoryPanel(EditorUI& ui)
		: EditorPanel(ui, "UndoHistory", "Undo History", Icons::History, false)
	{
	}

	void UndoHistoryPanel::JumpTo(size_t position)
	{
		const UndoSystem& undo = GetUI().GetEditor().GetUndo();
		while (undo.GetPosition() != position)
		{
			const size_t current = undo.GetPosition();
			const bool back = position < current;
			const size_t steps = std::min(back ? current - position : position - current, MaxStepsPerCommand);
			GetUI().Run(back ? "editor.undo" : "editor.redo", Json{ { "steps", steps } });
			// A failure (Run notifies it) or the end of the history makes no progress.
			if (undo.GetPosition() == current)
				break;
		}
	}

	void UndoHistoryPanel::OnDraw()
	{
		UndoSystem& undo = GetUI().GetEditor().GetUndo();
		const std::vector<UndoHistoryEntry> history = undo.GetHistory();
		const size_t position = undo.GetPosition();
		if (GetUI().GetEditor().IsPlaying())
			ImGui::TextColored(Theme::Warning, "%s Play mode history (discarded at Stop)", Icons::Info);

		// Row 0 is the initial state; row i the state after entry i.
		const bool focused = ImGui::IsWindowFocused();
		ImGui::PushStyleColor(ImGuiCol_Header, focused ? Theme::Selection : Theme::SelectionInactive);
		if (ImGui::Selectable(fmt::format("{}  Initial state", Icons::File).c_str(), position == 0) && position > 0)
			JumpTo(0);
		for (size_t i = 0; i < history.size(); i++)
		{
			const UndoHistoryEntry& entry = history[i];
			const size_t state = i + 1;
			const bool undone = state > position;
			ImGui::PushID(static_cast<int>(i));
			const char* icon = entry.Source == CommandSource::Remote ? Icons::Remote : (entry.Source == CommandSource::Plugin ? Icons::Plugin : Icons::Check);
			ImGui::PushStyleColor(ImGuiCol_Text, undone ? Theme::TextDisabled : Theme::Text);
			if (ImGui::Selectable(fmt::format("{}  {}", icon, entry.Name).c_str(), state == position) && state != position)
				JumpTo(state);
			ImGui::PopStyleColor();
			if (entry.Source == CommandSource::Remote)
				ImGui::SetItemTooltip("Made by remote control (an AI agent or the CLI)");
			ImGui::PopID();
		}
		ImGui::PopStyleColor();
		if (history.empty())
			Widgets::EmptyState(Icons::History, "Nothing to undo");
	}

}
