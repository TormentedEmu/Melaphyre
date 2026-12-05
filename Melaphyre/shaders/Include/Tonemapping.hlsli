#ifndef MP_TONEMAPPING_HLSLI
#define MP_TONEMAPPING_HLSLI

// Tonemappers (Docs/Design/SceneRenderer.md §15.3): exposed linear scene colour in, display-linear
// [0, 1] out.

// ACES fitted (Stephen Hill, BakingLab, MIT). Initialisers are row-major and used with mul(M, v).
static const float3x3 ACESInputMatrix = {
	0.59719, 0.35458, 0.04823,
	0.07600, 0.90834, 0.01566,
	0.02840, 0.13383, 0.83777
};
static const float3x3 ACESOutputMatrix = {
	1.60475, -0.53108, -0.07367,
	-0.10208, 1.10813, -0.00605,
	-0.00327, -0.07276, 1.07602
};

float3 TonemapACESFitted(float3 c)
{
	c = mul(ACESInputMatrix, c);
	const float3 a = c * (c + 0.0245786) - 0.000090537;
	const float3 b = c * (0.983729 * c + 0.4329510) + 0.238081;
	return saturate(mul(ACESOutputMatrix, a / b));
}

// AgX (Troy Sobotka) with the common 6th-order sigmoid fit; the inset/outset matrices are the widely
// used GLSL ones transposed for mul(M, v).
static const float3x3 AgXInset = {
	0.842479062253094, 0.0784335999999992, 0.0792237451477643,
	0.0423282422610123, 0.878468636469772, 0.0791661274605434,
	0.0423756549057051, 0.0784336, 0.879142973793104
};
static const float3x3 AgXOutset = {
	1.19687900512017, -0.0980208811401368, -0.0990297440797205,
	-0.0528968517574562, 1.15190312990417, -0.0989611768448433,
	-0.0529716355144438, -0.0980434501171241, 1.15107367264116
};

float3 TonemapAgX(float3 c)
{
	const float minEV = -12.47393;
	const float maxEV = 4.026069;
	c = mul(AgXInset, max(c, 1e-10));
	c = saturate((clamp(log2(c), minEV, maxEV) - minEV) / (maxEV - minEV));
	const float3 x2 = c * c;
	const float3 x4 = x2 * x2;
	c = 15.5 * x4 * x2 - 40.14 * x4 * c + 31.96 * x4 - 6.868 * x2 * c + 0.4298 * x2 + 0.1191 * c - 0.00232;
	c = mul(AgXOutset, c);
	// AgX's output is display-encoded; linearise it for the common output encoding.
	return saturate(pow(max(c, 0.0), 2.2));
}

// Khronos PBR Neutral (KhronosGroup/ToneMapping).
float3 TonemapPBRNeutral(float3 c)
{
	const float startCompression = 0.8 - 0.04;
	const float desaturation = 0.15;
	const float x = min(c.r, min(c.g, c.b));
	const float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
	c -= offset;
	const float peak = max(c.r, max(c.g, c.b));
	if (peak < startCompression)
		return saturate(c);
	const float d = 1.0 - startCompression;
	const float newPeak = 1.0 - d * d / (peak + d - startCompression);
	c *= newPeak / peak;
	const float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
	return saturate(lerp(c, newPeak.xxx, g));
}

float3 TonemapReinhard(float3 c)
{
	return c / (1.0 + c);
}

float3 TonemapNone(float3 c)
{
	return saturate(c);
}

#endif
