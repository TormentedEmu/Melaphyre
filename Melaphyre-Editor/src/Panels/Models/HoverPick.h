#pragma once

#include "Editor/ViewportService.h"

#include "Melaphyre/Core/Base.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <optional>

namespace Melaphyre {

	// What is under a dragged asset in the Scene view, from asynchronous picks that answer a frame or two later
	// (Docs/Design/Editor.md §15.6), for one hover at a time: one pick in flight, again when the cursor moved or
	// the scene changed, and answers of a hover that ended are dropped, also when they arrive during the next.
	class HoverPick
	{
	public:
		using Answer = std::optional<ViewportPick>;

		// What a pick depends on besides the pixel: the camera, the view's size, the icons (they take picks, the
		// DPI scale sizes them), the scene's edits and state, the game's frame while it plays (play mode shows no
		// preview, so its picks follow the game), a standing animation preview's time, and Alt (the preview's slots).
		struct VersionInputs
		{
			glm::mat4 ViewProjection = glm::mat4(1.0f);
			glm::uvec2 ViewSize = glm::uvec2(0);
			bool Icons = true;
			float ContentScale = 1.0f; // counts only with the icons
			uint64_t UndoVersion = 0;
			uint64_t StateVersion = 0;
			std::optional<uint64_t> PlayFrame;  // while the game plays
			std::optional<float> AnimationTime; // a standing animation preview's
			bool Alt = false;
		};
		static uint64_t MakeVersion(const VersionInputs& inputs);

		// Starts a hover, forgetting the last one and its picks in flight; ends one.
		void Begin();
		void End();
		bool IsActive() const { return m_State != nullptr; }

		// Whether to ask for `pixel` now: a hover is active, no pick is in flight, and the pixel or `version` (what
		// the pick depends on besides the pixel) changed since the last request.
		bool ShouldRequest(const glm::vec2& pixel, uint64_t version) const;
		// Records a request; the returned function takes its answer (a hover that ended since ignores it). It holds
		// the hover weakly, nothing else: whatever produces the answer runs before it and must outlive the pick.
		std::function<void(Answer)> Request(const glm::vec2& pixel, uint64_t version);

		// A pick of this hover answered; what it found.
		bool IsAnswered() const { return m_State && m_State->Answered; }
		Answer GetUnder() const { return m_State ? m_State->Under : Answer(); }
		// The answer is for `pixel` and `version` and none is in flight: a drop there may use it.
		bool IsCurrent(const glm::vec2& pixel, uint64_t version) const;
	private:
		struct State
		{
			Answer Under;
			bool Answered = false;
			bool Pending = false;
			glm::vec2 RequestPixel = glm::vec2(-1.0f);
			uint64_t RequestVersion = 0;
			glm::vec2 AnswerPixel = glm::vec2(-1.0f);
			uint64_t AnswerVersion = 0;
		};
		Ref<State> m_State;
	};

}
