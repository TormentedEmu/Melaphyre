#include "mppch.h"
#include "UIControls.h"

namespace Melaphyre {

	float UIControls::ClampSliderValue(const SliderComponent& slider, float value)
	{
		const float low = std::isfinite(slider.MinValue) ? std::min(slider.MinValue, slider.MaxValue) : 0.0f;
		const float high = std::isfinite(slider.MaxValue) ? std::max(slider.MinValue, slider.MaxValue) : low;
		float clamped = std::isfinite(value) ? value : low;
		if (slider.WholeNumbers)
			clamped = std::round(clamped);
		return std::min(std::max(clamped, low), std::max(low, high));
	}

	float UIControls::GetNormalizedValue(const SliderComponent& slider)
	{
		const float range = slider.MaxValue - slider.MinValue;
		if (!std::isfinite(range) || range == 0.0f)
			return 0.0f;
		return std::clamp((ClampSliderValue(slider, slider.Value) - slider.MinValue) / range, 0.0f, 1.0f);
	}

	float UIControls::GetValueAt(const SliderComponent& slider, float normalized)
	{
		const float t = std::isfinite(normalized) ? std::clamp(normalized, 0.0f, 1.0f) : 0.0f;
		return ClampSliderValue(slider, slider.MinValue + (slider.MaxValue - slider.MinValue) * t);
	}

	int UIControls::GetAxis(SliderDirection direction)
	{
		return direction == SliderDirection::LeftToRight || direction == SliderDirection::RightToLeft ? 0 : 1;
	}

	bool UIControls::IsReversed(SliderDirection direction)
	{
		return direction == SliderDirection::RightToLeft || direction == SliderDirection::BottomToTop;
	}

	const SelectableSettings* UIControls::FindSelectable(const entt::registry& registry, entt::entity entity)
	{
		if (!registry.valid(entity))
			return nullptr;
		if (const ButtonComponent* button = registry.try_get<ButtonComponent>(entity))
			return button;
		if (const ToggleComponent* toggle = registry.try_get<ToggleComponent>(entity))
			return toggle;
		return registry.try_get<SliderComponent>(entity);
	}

	SelectableSettings* UIControls::FindSelectable(entt::registry& registry, entt::entity entity)
	{
		return const_cast<SelectableSettings*>(FindSelectable(static_cast<const entt::registry&>(registry), entity));
	}

}
