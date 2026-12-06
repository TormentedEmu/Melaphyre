#include "mppch.h"
#include "Easing.h"

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		constexpr std::string_view s_Names[] = {
			"Linear",
			"InSine",
			"OutSine",
			"InOutSine",
			"InQuad",
			"OutQuad",
			"InOutQuad",
			"InCubic",
			"OutCubic",
			"InOutCubic",
			"InQuart",
			"OutQuart",
			"InOutQuart",
			"InQuint",
			"OutQuint",
			"InOutQuint",
			"InExpo",
			"OutExpo",
			"InOutExpo",
			"InCirc",
			"OutCirc",
			"InOutCirc",
			"InBack",
			"OutBack",
			"InOutBack",
			"InElastic",
			"OutElastic",
			"InOutElastic",
			"InBounce",
			"OutBounce",
			"InOutBounce",
		};
		static_assert(std::size(s_Names) == static_cast<size_t>(Ease::InOutBounce) + 1);

		constexpr float BackOvershoot = 1.70158f;

		float OutBounce(float t)
		{
			constexpr float n = 7.5625f;
			constexpr float d = 2.75f;
			if (t < 1.0f / d)
				return n * t * t;
			if (t < 2.0f / d)
			{
				t -= 1.5f / d;
				return n * t * t + 0.75f;
			}
			if (t < 2.5f / d)
			{
				t -= 2.25f / d;
				return n * t * t + 0.9375f;
			}
			t -= 2.625f / d;
			return n * t * t + 0.984375f;
		}

		// In, Out and InOut of t^power.
		float InPower(float t, int power)
		{
			return std::pow(t, static_cast<float>(power));
		}

		float OutPower(float t, int power)
		{
			return 1.0f - std::pow(1.0f - t, static_cast<float>(power));
		}

		float InOutPower(float t, int power)
		{
			return t < 0.5f ? std::pow(2.0f, static_cast<float>(power - 1)) * std::pow(t, static_cast<float>(power)) : 1.0f - std::pow(-2.0f * t + 2.0f, static_cast<float>(power)) * 0.5f;
		}

	}

	float Easing::Evaluate(Ease ease, float t)
	{
		if (!(t > 0.0f))
			return 0.0f;
		if (t >= 1.0f)
			return 1.0f;
		const float pi = glm::pi<float>();
		switch (ease)
		{
			case Ease::Linear: return t;
			case Ease::InSine: return 1.0f - std::cos(t * pi * 0.5f);
			case Ease::OutSine: return std::sin(t * pi * 0.5f);
			case Ease::InOutSine: return -(std::cos(pi * t) - 1.0f) * 0.5f;
			case Ease::InQuad: return InPower(t, 2);
			case Ease::OutQuad: return OutPower(t, 2);
			case Ease::InOutQuad: return InOutPower(t, 2);
			case Ease::InCubic: return InPower(t, 3);
			case Ease::OutCubic: return OutPower(t, 3);
			case Ease::InOutCubic: return InOutPower(t, 3);
			case Ease::InQuart: return InPower(t, 4);
			case Ease::OutQuart: return OutPower(t, 4);
			case Ease::InOutQuart: return InOutPower(t, 4);
			case Ease::InQuint: return InPower(t, 5);
			case Ease::OutQuint: return OutPower(t, 5);
			case Ease::InOutQuint: return InOutPower(t, 5);
			case Ease::InExpo: return std::pow(2.0f, 10.0f * t - 10.0f);
			case Ease::OutExpo: return 1.0f - std::pow(2.0f, -10.0f * t);
			case Ease::InOutExpo: return t < 0.5f ? std::pow(2.0f, 20.0f * t - 10.0f) * 0.5f : (2.0f - std::pow(2.0f, -20.0f * t + 10.0f)) * 0.5f;
			case Ease::InCirc: return 1.0f - std::sqrt(1.0f - t * t);
			case Ease::OutCirc: return std::sqrt(1.0f - (t - 1.0f) * (t - 1.0f));
			case Ease::InOutCirc: return t < 0.5f ? (1.0f - std::sqrt(1.0f - 4.0f * t * t)) * 0.5f : (std::sqrt(1.0f - std::pow(-2.0f * t + 2.0f, 2.0f)) + 1.0f) * 0.5f;
			case Ease::InBack: return (BackOvershoot + 1.0f) * t * t * t - BackOvershoot * t * t;
			case Ease::OutBack: return 1.0f + (BackOvershoot + 1.0f) * std::pow(t - 1.0f, 3.0f) + BackOvershoot * std::pow(t - 1.0f, 2.0f);
			case Ease::InOutBack:
			{
				constexpr float c = BackOvershoot * 1.525f;
				return t < 0.5f ? (std::pow(2.0f * t, 2.0f) * ((c + 1.0f) * 2.0f * t - c)) * 0.5f : (std::pow(2.0f * t - 2.0f, 2.0f) * ((c + 1.0f) * (t * 2.0f - 2.0f) + c) + 2.0f) * 0.5f;
			}
			case Ease::InElastic: return -std::pow(2.0f, 10.0f * t - 10.0f) * std::sin((t * 10.0f - 10.75f) * (2.0f * pi / 3.0f));
			case Ease::OutElastic: return std::pow(2.0f, -10.0f * t) * std::sin((t * 10.0f - 0.75f) * (2.0f * pi / 3.0f)) + 1.0f;
			case Ease::InOutElastic:
			{
				const float c = 2.0f * pi / 4.5f;
				return t < 0.5f ? -(std::pow(2.0f, 20.0f * t - 10.0f) * std::sin((20.0f * t - 11.125f) * c)) * 0.5f : (std::pow(2.0f, -20.0f * t + 10.0f) * std::sin((20.0f * t - 11.125f) * c)) * 0.5f + 1.0f;
			}
			case Ease::InBounce: return 1.0f - OutBounce(1.0f - t);
			case Ease::OutBounce: return OutBounce(t);
			case Ease::InOutBounce: return t < 0.5f ? (1.0f - OutBounce(1.0f - 2.0f * t)) * 0.5f : (1.0f + OutBounce(2.0f * t - 1.0f)) * 0.5f;
		}
		return t;
	}

	std::optional<Ease> Easing::FromName(std::string_view name)
	{
		for (size_t i = 0; i < std::size(s_Names); i++)
		{
			if (s_Names[i] == name)
				return static_cast<Ease>(i);
		}
		return std::nullopt;
	}

	std::string_view Easing::GetName(Ease ease)
	{
		const size_t index = static_cast<size_t>(ease);
		return index < std::size(s_Names) ? s_Names[index] : s_Names[0];
	}

	std::span<const std::string_view> Easing::GetNames()
	{
		return s_Names;
	}

}
