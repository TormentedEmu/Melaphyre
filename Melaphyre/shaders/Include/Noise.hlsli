#ifndef MP_NOISE_HLSLI
#define MP_NOISE_HLSLI

// Interleaved gradient noise (Jimenez 2014): a deterministic per-pixel value in [0, 1).
float InterleavedGradientNoise(float2 pixel)
{
	return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

float2x2 RotationMatrix(float angle)
{
	float s, c;
	sincos(angle, s, c);
	return float2x2(c, -s, s, c);
}

#endif
