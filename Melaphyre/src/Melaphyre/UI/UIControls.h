#pragma once

#include "Melaphyre/UI/UIComponents.h"

#include <entt/entt.hpp>

namespace Melaphyre {

	// Rules of the interactive components shared by layout, drawing and the event system.
	class UIControls
	{
	public:
		// `value` inside [MinValue, MaxValue] (either order), rounded for whole numbers; non-finite: MinValue.
		static float ClampSliderValue(const SliderComponent& slider, float value);
		// Where the value sits between MinValue and MaxValue (0 when they are equal).
		static float GetNormalizedValue(const SliderComponent& slider);
		// The value at a normalized position.
		static float GetValueAt(const SliderComponent& slider, float normalized);
		// 0 for horizontal sliders, 1 for vertical ones.
		static int GetAxis(SliderDirection direction);
		// The value grows towards the left (RightToLeft) or up (BottomToTop).
		static bool IsReversed(SliderDirection direction);

		// The selectable settings of a Button, Toggle or Slider on the entity, or null.
		static const SelectableSettings* FindSelectable(const entt::registry& registry, entt::entity entity);
		static SelectableSettings* FindSelectable(entt::registry& registry, entt::entity entity);
	};

}
