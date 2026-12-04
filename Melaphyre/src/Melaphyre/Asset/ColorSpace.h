#pragma once

#include <cmath>

namespace Melaphyre {

	// The exact sRGB transfer functions (IEC 61966-2-1) for one channel in [0, 1].
	class ColorSpace
	{
	public:
		static float SrgbToLinear(float value)
		{
			if (value == 1.0f)
				return 1.0f;
			return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
		}

		static float LinearToSrgb(float value)
		{
			if (!(value > 0.0f))
				return 0.0f;
			// 1 maps to exactly 1 (the formula rounds to 1.0000001 in float).
			if (value == 1.0f)
				return 1.0f;
			return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
		}
	};

}
