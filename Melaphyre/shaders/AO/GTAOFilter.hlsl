// GTAO filtering (Docs/Design/SceneRenderer.md §13, passes 3-4). DenoisePS: a depth-aware 3x3 blur
// at AO resolution (tent weights times depth similarity). UpsamplePS (half resolution): a 4-tap
// bilateral upsample to full resolution (bilinear weights times exp(-|dz| / (0.05 z))).

#include "ShaderInterop/PassConstants.h"

Texture2D<float> g_AO : register(t0, space0);
Texture2D<float> g_ViewDepth : register(t1, space0);   // AO resolution, mip 0
Texture2D<float> g_SceneDepth : register(t2, space0);  // full-resolution device depth (upsample)
[[vk::push_constant]] ConstantBuffer<AOFilterConstants> g_Filter;

float FullResolutionViewDepth(int2 pixel)
{
	const float deviceDepth = g_SceneDepth.Load(int3(pixel, 0));
	if ((g_Filter.Flags & AOFlagOrthographic) != 0)
		return g_Filter.DepthUnpack.z + (1.0 - deviceDepth) * (g_Filter.DepthUnpack.w - g_Filter.DepthUnpack.z);
	return 1.0 / max(deviceDepth * g_Filter.DepthUnpack.x + g_Filter.DepthUnpack.y, 1e-6);
}

float DepthWeight(float depth, float centerDepth)
{
	return exp(-abs(depth - centerDepth) * g_Filter.DenoiseBlurBeta / max(0.02 * centerDepth, 1e-4));
}

float DenoisePS(float4 position : SV_Position) : SV_Target0
{
	const int2 pixel = int2(position.xy);
	const int2 size = int2(round(1.0 / g_Filter.SourceTexelSize));
	const float centerDepth = g_ViewDepth.Load(int3(pixel, 0));
	float sum = 0.0;
	float weightSum = 0.0;
	[unroll]
	for (int y = -1; y <= 1; ++y)
	{
		[unroll]
		for (int x = -1; x <= 1; ++x)
		{
			const int2 tap = clamp(pixel + int2(x, y), int2(0, 0), size - 1);
			const float spatial = (x == 0 ? 2.0 : 1.0) * (y == 0 ? 2.0 : 1.0);
			const float weight = spatial * DepthWeight(g_ViewDepth.Load(int3(tap, 0)), centerDepth);
			sum += g_AO.Load(int3(tap, 0)) * weight;
			weightSum += weight;
		}
	}
	return sum / max(weightSum, 1e-6);
}

float UpsamplePS(float4 position : SV_Position) : SV_Target0
{
	const float2 sourcePosition = position.xy * 0.5 - 0.5;
	const int2 base = int2(floor(sourcePosition));
	const float2 fraction = sourcePosition - base;
	const int2 size = int2(round(1.0 / g_Filter.SourceTexelSize));
	const float centerDepth = FullResolutionViewDepth(int2(position.xy));
	float sum = 0.0;
	float weightSum = 0.0;
	[unroll]
	for (int i = 0; i < 4; ++i)
	{
		const int2 offset = int2(i & 1, i >> 1);
		const int2 tap = clamp(base + offset, int2(0, 0), size - 1);
		const float bilinear = (offset.x == 1 ? fraction.x : 1.0 - fraction.x) * (offset.y == 1 ? fraction.y : 1.0 - fraction.y);
		const float depth = g_ViewDepth.Load(int3(tap, 0));
		const float weight = max(bilinear, 1e-3) * exp(-abs(depth - centerDepth) / max(0.05 * centerDepth, 1e-4));
		sum += g_AO.Load(int3(tap, 0)) * weight;
		weightSum += weight;
	}
	return sum / max(weightSum, 1e-6);
}
