#pragma once

#include "Panels/EditorPanel.h"
#include "Panels/Models/ConsoleModel.h"

namespace Melaphyre {

	// The Console (Docs/Design/Editor.md §13.4): the engine log with level toggles and counts, collapse,
	// clear (and clear on play), error pause, a search field (words AND, -word, "phrase"), a details pane
	// with selectable text, and file:line links that open scripts in the external editor.
	class ConsolePanel final : public EditorPanel
	{
	public:
		explicit ConsolePanel(EditorUI& ui);

		// Copies new log entries (every frame, also while the panel is hidden, so counts stay right);
		// returns whether one of them is an error (error pause).
		bool Poll();
		void Clear();
		ConsoleModel& GetModel() { return m_Model; }
	protected:
		void OnDraw() override;
	private:
		void DrawRow(const ConsoleRow& row, size_t index);
	private:
		ConsoleModel m_Model;
		// The level and collapse toggles come from the view state each frame (they are persisted); the
		// search text and sources are the panel's own.
		ConsoleFilter m_Filter;
		uint64_t m_SelectedSequence = 0;
		bool m_AutoScroll = true;
		size_t m_LastRowCount = 0;
		float m_DetailsHeight = 90.0f;
	};

}
