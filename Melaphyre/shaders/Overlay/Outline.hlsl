// Selection outline (Docs/Design/SceneRenderer.md §16.4): outside the selection mask, the largest mask
// value within Thickness pixels picks the colour: 1.0 selected, 0.7 a child of the selection (lighter
// tint), 0.4 an occluded part (faded).

#include "ShaderInterop/PassConstants.h"

Texture2D<float> g_Mask : register(t0, space0);
[[vk::push_constant]] ConstantBuffer<OutlineConstants> g_Outline;

float4 MainPS(float4 position : SV_Position) : SV_Target0
{
	const int2 pixel = int2(position.xy);
	uint width, height;
	g_Mask.GetDimensions(width, height);
	const int2 size = int2(width, height);
	if (g_Mask.Load(int3(pixel, 0)) > 0.0)
		return float4(0.0, 0.0, 0.0, 0.0);

	const float radius = max(g_Outline.Thickness, 1.0);
	float value = 0.0;
	[unroll]
	for (int i = 0; i < 16; ++i)
	{
		const float angle = i * (6.28318530718 / 16.0);
		[unroll]
		for (int ring = 1; ring <= 2; ++ring)
		{
			const int2 offset = int2(round(float2(cos(angle), sin(angle)) * radius * ring * 0.5));
			const int2 tap = clamp(pixel + offset, int2(0, 0), size - 1);
			value = max(value, g_Mask.Load(int3(tap, 0)));
		}
	}
	if (value >= 0.95)
		return g_Outline.Color;
	if (value >= 0.65)
		return g_Outline.ChildColor;
	if (value >= 0.35)
		return float4(g_Outline.Color.rgb, g_Outline.Color.a * g_Outline.OccludedAlpha);
	return float4(0.0, 0.0, 0.0, 0.0);
}
