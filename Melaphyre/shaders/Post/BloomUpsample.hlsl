// Bloom upsampling (Docs/Design/SceneRenderer.md §15.2): a 3x3 tent of the smaller level, added to the
// larger one (additive blending), from the smallest level up; mip 0 ends up holding every level.

#include "ShaderInterop/PassConstants.h"

Texture2D<float4> g_Source : register(t0, space0);
StructuredBuffer<float4> g_Exposure : register(t1, space0);
SamplerState g_LinearClamp : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<BloomConstants> g_Bloom;

struct PSInput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
};

float3 Tap(float2 uv, float2 offset)
{
	return g_Source.SampleLevel(g_LinearClamp, uv + offset * g_Bloom.SourceTexelSize * g_Bloom.FilterRadius, 0.0).rgb;
}

float4 MainPS(PSInput input) : SV_Target0
{
	const float2 uv = input.UV;
	float3 sum = Tap(uv, float2(0.0, 0.0)) * 4.0;
	sum += (Tap(uv, float2(-1.0, 0.0)) + Tap(uv, float2(1.0, 0.0)) + Tap(uv, float2(0.0, -1.0)) + Tap(uv, float2(0.0, 1.0))) * 2.0;
	sum += Tap(uv, float2(-1.0, -1.0)) + Tap(uv, float2(1.0, -1.0)) + Tap(uv, float2(-1.0, 1.0)) + Tap(uv, float2(1.0, 1.0));
	return float4(sum / 16.0, 1.0);
}
