// GTAO depth prefilter (Docs/Design/SceneRenderer.md §13, pass 1): mip 0 = linear view depth at AO
// resolution (the nearest of the 2x2 source depths at half resolution), mips 1-4 = XeGTAO's weighted
// 2x2 filter. MP_FIRST_MIP=1 reads the scene depth (reversed Z), otherwise the previous view-depth mip.

#include "ShaderInterop/PassConstants.h"

#ifndef MP_FIRST_MIP
	#define MP_FIRST_MIP 0
#endif

Texture2D<float> g_Source : register(t0, space0);
[[vk::push_constant]] ConstantBuffer<AODepthConstants> g_Constants;

float ViewDepth(float deviceDepth)
{
	if ((g_Constants.Flags & AOFlagOrthographic) != 0)
		return g_Constants.DepthUnpack.z + (1.0 - deviceDepth) * (g_Constants.DepthUnpack.w - g_Constants.DepthUnpack.z);
	// Reversed-Z infinite projection: depth 0 (the sky) maps to a huge but finite distance.
	return 1.0 / max(deviceDepth * g_Constants.DepthUnpack.x + g_Constants.DepthUnpack.y, 1e-6);
}

float LoadSource(int2 texel)
{
	return g_Source.Load(int3(clamp(texel, int2(0, 0), int2(g_Constants.SourceSize) - 1), 0));
}

float MainPS(float4 position : SV_Position) : SV_Target0
{
	const int2 pixel = int2(position.xy);
#if MP_FIRST_MIP
	if ((g_Constants.Flags & AOFlagHalfResolution) == 0)
		return ViewDepth(LoadSource(pixel));
	const int2 base = pixel * 2;
	const float d0 = ViewDepth(LoadSource(base));
	const float d1 = ViewDepth(LoadSource(base + int2(1, 0)));
	const float d2 = ViewDepth(LoadSource(base + int2(0, 1)));
	const float d3 = ViewDepth(LoadSource(base + int2(1, 1)));
	return min(min(d0, d1), min(d2, d3));
#else
	const int2 base = pixel * 2;
	const float d0 = LoadSource(base);
	const float d1 = LoadSource(base + int2(1, 0));
	const float d2 = LoadSource(base + int2(0, 1));
	const float d3 = LoadSource(base + int2(1, 1));
	const float maxDepth = max(max(d0, d1), max(d2, d3));
	const float w0 = saturate((maxDepth - d0) * g_Constants.FalloffMul + g_Constants.FalloffAdd);
	const float w1 = saturate((maxDepth - d1) * g_Constants.FalloffMul + g_Constants.FalloffAdd);
	const float w2 = saturate((maxDepth - d2) * g_Constants.FalloffMul + g_Constants.FalloffAdd);
	const float w3 = saturate((maxDepth - d3) * g_Constants.FalloffMul + g_Constants.FalloffAdd);
	const float weightSum = w0 + w1 + w2 + w3;
	return weightSum > 0.0 ? (w0 * d0 + w1 * d1 + w2 * d2 + w3 * d3) / weightSum : maxDepth;
#endif
}
