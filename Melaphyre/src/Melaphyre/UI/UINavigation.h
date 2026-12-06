#pragma once

#include "Melaphyre/UI/RectLayout.h"
#include "Melaphyre/UI/UIComponents.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <span>

namespace Melaphyre {

	enum class UIMoveDirection : uint8_t
	{
		Up = 0,
		Down,
		Left,
		Right
	};

	// A selectable that navigation may move to (interactable, active, navigation not None).
	struct UINavigationCandidate
	{
		entt::entity Entity = entt::null;
		UIRect Bounds; // screen pixels
	};

	// Keyboard and gamepad navigation between selectables (Docs/Design/UI.md §10): pure, unit-tested.
	class UINavigation
	{
	public:
		// The screen direction of a move (y down).
		static glm::vec2 GetDirection(UIMoveDirection direction);
		// Whether a selectable with this navigation mode moves automatically in `direction` (Explicit and
		// None do not; Horizontal and Vertical only along their axis).
		static bool AllowsAutomatic(NavigationMode mode, UIMoveDirection direction);
		// Unity's automatic search: from the point of `from`'s edge in the move direction, the candidate
		// whose centre lies ahead with the highest dot / distance², `exclude` skipped. entt::null: none.
		static entt::entity FindNeighbour(const UIRect& from, UIMoveDirection direction, std::span<const UINavigationCandidate> candidates, entt::entity exclude);
	};

}
