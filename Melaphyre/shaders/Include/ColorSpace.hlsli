#ifndef MP_COLOR_SPACE_HLSLI
#define MP_COLOR_SPACE_HLSLI

// Exact sRGB transfer functions (IEC 61966-2-1), per channel.

float3 SrgbToLinear(float3 color)
{
	const float3 low = color / 12.92;
	const float3 high = pow(max((color + 0.055) / 1.055, 0.0), 2.4);
	return select(color <= 0.04045, low, high);
}

float3 LinearToSrgb(float3 color)
{
	const float3 low = color * 12.92;
	const float3 high = 1.055 * pow(max(color, 0.0), 1.0 / 2.4) - 0.055;
	return select(color <= 0.0031308, low, high);
}

#endif
