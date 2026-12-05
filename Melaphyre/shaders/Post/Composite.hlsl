// Composite (Docs/Design/SceneRenderer.md §15): exposure, bloom, tonemapping and output encoding of
// the HDR scene into the display-encoded LDR target. MP_TONEMAPPER: 0 None, 1 ACES, 2 AgX,
// 3 PBR Neutral, 4 Reinhard. With CompositeFlagLumaInAlpha the alpha channel carries the encoded
// luma for FXAA; otherwise it is 1.

#include "ColorSpace.hlsli"
#include "Tonemapping.hlsli"
#include "ShaderInterop/PassConstants.h"

#ifndef MP_TONEMAPPER
	#define MP_TONEMAPPER 1
#endif

Texture2D<float4> g_HDR : register(t0, space0);
Texture2D<float4> g_Bloom : register(t1, space0);
StructuredBuffer<float4> g_Exposure : register(t2, space0); // x = EV, y = 2^EV
SamplerState g_LinearClamp : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<CompositeConstants> g_Composite;

struct PSInput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
};

float3 Tonemap(float3 color)
{
#if MP_TONEMAPPER == 0
	return TonemapNone(color);
#elif MP_TONEMAPPER == 1
	return TonemapACESFitted(color);
#elif MP_TONEMAPPER == 2
	return TonemapAgX(color);
#elif MP_TONEMAPPER == 3
	return TonemapPBRNeutral(color);
#else
	return TonemapReinhard(color);
#endif
}

float4 MainPS(PSInput input) : SV_Target0
{
	float3 color = g_HDR.Load(int3(input.Position.xy, 0)).rgb;
	// NaN or negative inputs (bad content) never reach the display.
	color = select(color >= 0.0, color, float3(0.0, 0.0, 0.0));

	float exposure = g_Composite.ExposureMultiplier;
	if ((g_Composite.Flags & CompositeFlagAutoExposure) != 0)
		exposure *= g_Exposure[0].y;
	color *= exposure;
	if ((g_Composite.Flags & CompositeFlagBloom) != 0)
		color += g_Bloom.SampleLevel(g_LinearClamp, input.UV, 0.0).rgb * g_Composite.BloomIntensity;

	const float3 display = pow(saturate(Tonemap(color)), 2.2 / g_Composite.Gamma);
	const float3 encoded = LinearToSrgb(display);
	const float alpha = (g_Composite.Flags & CompositeFlagLumaInAlpha) != 0 ? dot(encoded, float3(0.299, 0.587, 0.114)) : 1.0;
	return float4(encoded, alpha);
}
