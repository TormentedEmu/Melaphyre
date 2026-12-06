#pragma once

#include "Panels/EditorPanel.h"

namespace Melaphyre {

	// Undo History (Docs/Design/Editor.md §13.12): the entries of the active history (the play history
	// while playing) with the current position; clicking an entry undoes or redoes to it through
	// editor.undo / editor.redo.
	class UndoHistoryPanel final : public EditorPanel
	{
	public:
		// editor.undo and editor.redo take at most this many steps per call.
		static constexpr size_t MaxStepsPerCommand = 100;

		explicit UndoHistoryPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(360.0f, 480.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(260.0f, 180.0f); }

		// Undoes or redoes to a history position (0: the initial state, i: the state after entry i), in
		// commands of at most MaxStepsPerCommand steps; stops at a failure (notified) or the history's end.
		void JumpTo(size_t position);
	protected:
		void OnDraw() override;
	};

}
