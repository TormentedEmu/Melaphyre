#pragma once

#include "Panels/EditorPanel.h"

#include "Melaphyre/Scripting/ScriptEngine.h"

#include <glm/glm.hpp>

#include <utility>

namespace Melaphyre {

	class Event;

	// The Game view (Docs/Design/Editor.md §16): the active scene's primary camera at the chosen aspect or
	// resolution (letterboxed), maximize on play, stats, and the input router: while playing, unpaused and
	// focused, window input goes to the game (mouse positions in render-target pixels), and the game's
	// cursor lock is honoured until Escape, focus loss, a hidden view or Stop.
	class GameViewPanel final : public EditorPanel
	{
	public:
		explicit GameViewPanel(EditorUI& ui);

		// Whether window input goes to the game now: playing and not paused, the view drawn and focused,
		// no text field active and no popup open.
		bool OwnsInput();
		// Forwards a window event to the game when it owns input; returns whether it did.
		bool RouteEvent(Event& event);
		// The game asked for a cursor state (EditorContext's cursor listener).
		void OnCursorRequest(const CursorState& state);
		// Ends input ownership: every key and button the game holds is released, and the cursor lock.
		void ReleaseInput();
		// Mouse position in render-target pixels for a window position.
		glm::vec2 ToRenderPixels(const glm::vec2& windowPosition) const;
		// The game image's screen rectangle in the last drawn frame.
		std::pair<ImVec2, ImVec2> GetImageRect() const;
	protected:
		void OnDraw() override;
		void OnNotDrawn() override;
		ImGuiWindowFlags GetWindowFlags() const override;
		bool HasPadding() const override { return false; }
	private:
		void DrawToolbar();
		void UpdateOwnership();
		// The game's claim in the editor's cursor-capture arbitration.
		void SetCursorCaptured(bool captured);
	private:
		bool m_OwnedInput = false;
		bool m_PopupOpen = false;
		glm::vec2 m_ImageMin = glm::vec2(0.0f);
		glm::vec2 m_ImageSize = glm::vec2(1.0f);
		glm::uvec2 m_RenderSize = glm::uvec2(1);
		CursorState m_RequestedCursor;
		bool m_CursorCaptured = false;
	};

}
