#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace Melaphyre {

	// Robert Penner's easing functions (Docs/Design/Animation.md §10.2): progress t in [0, 1] to an eased
	// progress, 0 at t = 0 and 1 at t = 1. Back and Elastic overshoot [0, 1] in between.
	enum class Ease : uint8_t
	{
		Linear = 0,
		InSine,
		OutSine,
		InOutSine,
		InQuad,
		OutQuad,
		InOutQuad,
		InCubic,
		OutCubic,
		InOutCubic,
		InQuart,
		OutQuart,
		InOutQuart,
		InQuint,
		OutQuint,
		InOutQuint,
		InExpo,
		OutExpo,
		InOutExpo,
		InCirc,
		OutCirc,
		InOutCirc,
		InBack,
		OutBack,
		InOutBack,
		InElastic,
		OutElastic,
		InOutElastic,
		InBounce,
		OutBounce,
		InOutBounce
	};

	class Easing
	{
	public:
		// The eased progress; t is clamped to [0, 1] (NaN counts as 0).
		static float Evaluate(Ease ease, float t);
		// "Linear", "InSine", ... "InOutBounce" (case-sensitive).
		static std::optional<Ease> FromName(std::string_view name);
		static std::string_view GetName(Ease ease);
		static std::span<const std::string_view> GetNames();
	};

}
