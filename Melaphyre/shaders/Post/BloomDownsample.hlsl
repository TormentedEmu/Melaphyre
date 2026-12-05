// Bloom downsampling (Docs/Design/SceneRenderer.md §15.2): Jimenez's 13-tap filter. The first pass
// (MP_FIRST_PASS=1) reads the HDR scene, applies the exposure, the soft-knee threshold per tap and the
// Karis average (fireflies), and replaces NaN/Inf with 0.

#include "ShaderInterop/PassConstants.h"

#ifndef MP_FIRST_PASS
	#define MP_FIRST_PASS 0
#endif

Texture2D<float4> g_Source : register(t0, space0);
StructuredBuffer<float4> g_Exposure : register(t1, space0);
SamplerState g_LinearClamp : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<BloomConstants> g_Bloom;

struct PSInput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
};

float3 SoftThreshold(float3 color)
{
	const float brightness = max(color.r, max(color.g, color.b));
	const float knee = g_Bloom.Knee;
	float soft = clamp(brightness - g_Bloom.Threshold + knee, 0.0, 2.0 * knee);
	soft = soft * soft / (4.0 * knee + 1e-5);
	const float contribution = max(soft, brightness - g_Bloom.Threshold) / max(brightness, 1e-5);
	return color * contribution;
}

float3 Tap(float2 uv, float2 offset)
{
	float3 color = g_Source.SampleLevel(g_LinearClamp, uv + offset * g_Bloom.SourceTexelSize, 0.0).rgb;
#if MP_FIRST_PASS
	color = select(and(color >= 0.0, color <= 65504.0), color, float3(0.0, 0.0, 0.0));
	float exposure = g_Bloom.ExposureMultiplier;
	if ((g_Bloom.Flags & BloomFlagAutoExposure) != 0)
		exposure *= g_Exposure[0].y;
	color = SoftThreshold(color * exposure);
#endif
	return color;
}

float Luma(float3 color)
{
	return dot(color, float3(0.2126, 0.7152, 0.0722));
}

float3 KarisBox(float3 a, float3 b, float3 c, float3 d)
{
	return (a + b + c + d) * 0.25;
}

float4 MainPS(PSInput input) : SV_Target0
{
	const float2 uv = input.UV;
	const float3 a = Tap(uv, float2(-2.0, 2.0));
	const float3 b = Tap(uv, float2(0.0, 2.0));
	const float3 c = Tap(uv, float2(2.0, 2.0));
	const float3 d = Tap(uv, float2(-2.0, 0.0));
	const float3 e = Tap(uv, float2(0.0, 0.0));
	const float3 f = Tap(uv, float2(2.0, 0.0));
	const float3 g = Tap(uv, float2(-2.0, -2.0));
	const float3 h = Tap(uv, float2(0.0, -2.0));
	const float3 i = Tap(uv, float2(2.0, -2.0));
	const float3 j = Tap(uv, float2(-1.0, 1.0));
	const float3 k = Tap(uv, float2(1.0, 1.0));
	const float3 l = Tap(uv, float2(-1.0, -1.0));
	const float3 m = Tap(uv, float2(1.0, -1.0));

#if MP_FIRST_PASS
	// Karis average: each 2x2 box weighted by 1 / (1 + luma), renormalised.
	const float3 boxes[5] = { KarisBox(a, b, d, e), KarisBox(b, c, e, f), KarisBox(d, e, g, h), KarisBox(e, f, h, i), KarisBox(j, k, l, m) };
	const float boxWeights[5] = { 0.125, 0.125, 0.125, 0.125, 0.5 };
	float3 sum = float3(0.0, 0.0, 0.0);
	float weightSum = 0.0;
	[unroll]
	for (uint box = 0; box < 5; ++box)
	{
		const float weight = boxWeights[box] / (1.0 + Luma(boxes[box]));
		sum += boxes[box] * weight;
		weightSum += weight;
	}
	const float3 result = sum / weightSum;
#else
	const float3 result = 0.125 * e + 0.03125 * (a + c + g + i) + 0.0625 * (b + d + f + h) + 0.125 * (j + k + l + m);
#endif
	return float4(min(result, 65504.0), 1.0);
}
