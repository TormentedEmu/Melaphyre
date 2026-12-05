// FXAA (Docs/Design/SceneRenderer.md §15.4): Melaphyre's implementation of Lottes' FXAA 3.11 quality
// algorithm on the display-encoded image, luma in alpha. Local contrast test, edge orientation from the
// 3x3 luma gradient, a search along the edge, blending by the distance to the nearer end, and the
// sub-pixel aliasing term; the larger blend wins.

#include "ShaderInterop/PassConstants.h"

Texture2D<float4> g_Source : register(t0, space0);
SamplerState g_LinearClamp : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<FXAAConstants> g_FXAA;

struct PSInput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
};

static const uint SearchSteps = 8;
static const float SearchOffsets[SearchSteps] = { 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0 };

float LumaAt(float2 uv)
{
	return g_Source.SampleLevel(g_LinearClamp, uv, 0.0).a;
}

float LumaOffset(float2 uv, int2 offset)
{
	return g_Source.SampleLevel(g_LinearClamp, uv + float2(offset) * g_FXAA.InvTextureSize, 0.0).a;
}

float4 MainPS(PSInput input) : SV_Target0
{
	const float2 uv = input.UV;
	const float2 texel = g_FXAA.InvTextureSize;
	const float4 center = g_Source.SampleLevel(g_LinearClamp, uv, 0.0);
	const float lumaCenter = center.a;
	const float lumaN = LumaOffset(uv, int2(0, -1));
	const float lumaS = LumaOffset(uv, int2(0, 1));
	const float lumaE = LumaOffset(uv, int2(1, 0));
	const float lumaW = LumaOffset(uv, int2(-1, 0));

	const float lumaMax = max(lumaCenter, max(max(lumaN, lumaS), max(lumaE, lumaW)));
	const float lumaMin = min(lumaCenter, min(min(lumaN, lumaS), min(lumaE, lumaW)));
	const float range = lumaMax - lumaMin;
	if (range < max(g_FXAA.EdgeThresholdMin, lumaMax * g_FXAA.EdgeThreshold))
		return float4(center.rgb, 1.0);

	const float lumaNW = LumaOffset(uv, int2(-1, -1));
	const float lumaNE = LumaOffset(uv, int2(1, -1));
	const float lumaSW = LumaOffset(uv, int2(-1, 1));
	const float lumaSE = LumaOffset(uv, int2(1, 1));

	// Edge orientation from the 3x3 gradient.
	const float edgeHorizontal = abs(-2.0 * lumaW + lumaNW + lumaSW) + 2.0 * abs(-2.0 * lumaCenter + lumaN + lumaS) + abs(-2.0 * lumaE + lumaNE + lumaSE);
	const float edgeVertical = abs(-2.0 * lumaN + lumaNW + lumaNE) + 2.0 * abs(-2.0 * lumaCenter + lumaW + lumaE) + abs(-2.0 * lumaS + lumaSW + lumaSE);
	const bool horizontal = edgeHorizontal >= edgeVertical;

	// The side with the steeper gradient.
	const float luma1 = horizontal ? lumaN : lumaW;
	const float luma2 = horizontal ? lumaS : lumaE;
	const float gradient1 = luma1 - lumaCenter;
	const float gradient2 = luma2 - lumaCenter;
	const bool steeperFirst = abs(gradient1) >= abs(gradient2);
	const float gradientScaled = 0.25 * max(abs(gradient1), abs(gradient2));
	float stepLength = horizontal ? texel.y : texel.x;
	float lumaLocalAverage;
	if (steeperFirst)
	{
		stepLength = -stepLength;
		lumaLocalAverage = 0.5 * (luma1 + lumaCenter);
	}
	else
	{
		lumaLocalAverage = 0.5 * (luma2 + lumaCenter);
	}

	// Search both ways along the edge, half a texel towards the steeper side.
	float2 edgeUV = uv;
	if (horizontal)
		edgeUV.y += stepLength * 0.5;
	else
		edgeUV.x += stepLength * 0.5;
	const float2 direction = horizontal ? float2(texel.x, 0.0) : float2(0.0, texel.y);

	float2 uv1 = edgeUV - direction;
	float2 uv2 = edgeUV + direction;
	float lumaEnd1 = LumaAt(uv1) - lumaLocalAverage;
	float lumaEnd2 = LumaAt(uv2) - lumaLocalAverage;
	bool reached1 = abs(lumaEnd1) >= gradientScaled;
	bool reached2 = abs(lumaEnd2) >= gradientScaled;
	[unroll]
	for (uint i = 0; i < SearchSteps; ++i)
	{
		if (reached1 && reached2)
			break;
		if (!reached1)
		{
			uv1 -= direction * SearchOffsets[i];
			lumaEnd1 = LumaAt(uv1) - lumaLocalAverage;
			reached1 = abs(lumaEnd1) >= gradientScaled;
		}
		if (!reached2)
		{
			uv2 += direction * SearchOffsets[i];
			lumaEnd2 = LumaAt(uv2) - lumaLocalAverage;
			reached2 = abs(lumaEnd2) >= gradientScaled;
		}
	}

	const float distance1 = horizontal ? (uv.x - uv1.x) : (uv.y - uv1.y);
	const float distance2 = horizontal ? (uv2.x - uv.x) : (uv2.y - uv.y);
	const bool closerFirst = distance1 < distance2;
	const float distanceFinal = min(distance1, distance2);
	const float edgeLength = distance1 + distance2;
	const bool centerSmaller = lumaCenter < lumaLocalAverage;
	const bool correctVariation = ((closerFirst ? lumaEnd1 : lumaEnd2) < 0.0) != centerSmaller;
	const float edgeOffset = correctVariation ? -distanceFinal / max(edgeLength, 1e-8) + 0.5 : 0.0;

	// Sub-pixel aliasing.
	const float lumaAverage = (2.0 * (lumaN + lumaS + lumaE + lumaW) + lumaNW + lumaNE + lumaSW + lumaSE) / 12.0;
	const float subPixelOffset1 = saturate(abs(lumaAverage - lumaCenter) / range);
	const float subPixelOffset2 = (-2.0 * subPixelOffset1 + 3.0) * subPixelOffset1 * subPixelOffset1;
	const float subPixelOffset = subPixelOffset2 * subPixelOffset2 * g_FXAA.Subpixel;

	const float finalOffset = max(edgeOffset, subPixelOffset);
	float2 finalUV = uv;
	if (horizontal)
		finalUV.y += finalOffset * stepLength;
	else
		finalUV.x += finalOffset * stepLength;
	return float4(g_Source.SampleLevel(g_LinearClamp, finalUV, 0.0).rgb, 1.0);
}
