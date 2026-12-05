// Luminance histogram for auto exposure (Docs/Design/SceneRenderer.md §15.1): 256 bins of log2
// luminance in groupshared memory, one atomic add per bin and group into the global histogram
// (cleared every frame). Bin 0 counts pixels darker than 1e-5.

#include "ShaderInterop/PassConstants.h"

Texture2D<float4> g_HDR : register(t0, space0);
RWByteAddressBuffer g_Histogram : register(u0, space0);
[[vk::push_constant]] ConstantBuffer<HistogramConstants> g_Constants;

groupshared uint s_Bins[256];

uint LuminanceBin(float3 color)
{
	const float luminance = dot(color, float3(0.2126, 0.7152, 0.0722));
	if (!(luminance >= 1e-5))
		return 0;
	const float t = saturate((log2(luminance) - g_Constants.MinLogLuminance) * g_Constants.InvLogLuminanceRange);
	return 1 + (uint)(t * 254.0);
}

[numthreads(16, 16, 1)]
void CSMain(uint3 dispatchID : SV_DispatchThreadID, uint threadIndex : SV_GroupIndex)
{
	s_Bins[threadIndex] = 0;
	GroupMemoryBarrierWithGroupSync();

	if (all(dispatchID.xy < g_Constants.InputSize))
	{
		const float3 color = g_HDR.Load(int3(dispatchID.xy, 0)).rgb;
		InterlockedAdd(s_Bins[LuminanceBin(color)], 1);
	}
	GroupMemoryBarrierWithGroupSync();

	if (s_Bins[threadIndex] != 0)
		g_Histogram.InterlockedAdd(threadIndex * 4, s_Bins[threadIndex]);
}
