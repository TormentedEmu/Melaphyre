// Mip chain generation (Melaphyre/Renderer/MipGenerator): one fullscreen pass per destination mip
// level and array slice. Each destination texel is the exact box filter of the source texels it
// covers, per axis: two taps (1/2, 1/2) when the source size n is even; when n is odd (destination
// size m = n / 2) three taps 2x, 2x+1, 2x+2 weighted (m - x)/n, m/n, (x + 1)/n. sRGB textures are
// decoded by the load and encoded by the render target view, so filtering happens in linear space.

#include "Common.hlsli"

// Mirrored by MipPushConstants in MipGenerator.cpp.
struct MipPushConstants
{
	uint2 SourceSize;
	uint2 Padding;
};

[[vk::push_constant]] ConstantBuffer<MipPushConstants> g_Push;

// A view of exactly one mip level (the source level) of one array slice. Array and cube textures
// can only be viewed as arrays (MP_MIP_ARRAY=1); the view still holds just the one slice.
#ifndef MP_MIP_ARRAY
	#define MP_MIP_ARRAY 0
#endif

#if MP_MIP_ARRAY
Texture2DArray<float4> g_Source : register(t0, space0);

float4 LoadSource(uint2 texel)
{
	return g_Source.Load(int4(texel, 0, 0));
}
#else
Texture2D<float4> g_Source : register(t0, space0);

float4 LoadSource(uint2 texel)
{
	return g_Source.Load(int3(texel, 0));
}
#endif

struct VSOutput
{
	float4 Position : SV_Position;
};

VSOutput MainVS(uint vertexID : SV_VertexID)
{
	VSOutput output;
	output.Position = MakeFullscreenTriangle(vertexID).Position;
	return output;
}

struct AxisTaps
{
	uint3 Texels;
	float3 Weights;
};

AxisTaps ComputeAxisTaps(uint sourceSize, uint destination)
{
	AxisTaps taps;
	if (sourceSize <= 1)
	{
		taps.Texels = uint3(0, 0, 0);
		taps.Weights = float3(1.0, 0.0, 0.0);
	}
	else if ((sourceSize & 1) == 0)
	{
		taps.Texels = uint3(2 * destination, 2 * destination + 1, 2 * destination + 1);
		taps.Weights = float3(0.5, 0.5, 0.0);
	}
	else
	{
		const uint half = sourceSize / 2;
		taps.Texels = uint3(2 * destination, 2 * destination + 1, 2 * destination + 2);
		taps.Weights = float3(float(half - destination), float(half), float(destination + 1)) / float(sourceSize);
	}
	return taps;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	const uint2 destination = uint2(input.Position.xy);
	const AxisTaps tapsX = ComputeAxisTaps(g_Push.SourceSize.x, destination.x);
	const AxisTaps tapsY = ComputeAxisTaps(g_Push.SourceSize.y, destination.y);

	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	[unroll]
	for (uint y = 0; y < 3; y++)
	{
		[unroll]
		for (uint x = 0; x < 3; x++)
		{
			const float weight = tapsX.Weights[x] * tapsY.Weights[y];
			// Zero-weight taps are skipped, so an infinite texel outside the footprint never yields NaN.
			if (weight != 0.0)
				sum += weight * LoadSource(uint2(tapsX.Texels[x], tapsY.Texels[y]));
		}
	}
	return sum;
}
