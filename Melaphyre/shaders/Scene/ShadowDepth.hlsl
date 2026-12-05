// Shadow-map depth (Docs/Design/SceneRenderer.md §11, pass 1): opaque casters write depth only (no
// pixel shader); alpha-masked casters (MP_ALPHA_MASK=1) discard below the material's cutoff.

#include "ShaderInterop/DrawConstants.h"

#ifndef MP_ALPHA_MASK
	#define MP_ALPHA_MASK 0
#endif

[[vk::push_constant]] ConstantBuffer<ShadowDrawConstants> g_Shadow;

#if MP_ALPHA_MASK
	#define MP_BIND_MATERIAL
	#include "SceneBindings.hlsli"
	#include "MaterialSampling.hlsli"
#endif

struct VSInput
{
	[[vk::location(0)]] float3 Position : POSITION;
#if MP_ALPHA_MASK
	[[vk::location(1)]] float2 UV0 : TEXCOORD0;
	[[vk::location(2)]] float2 UV1 : TEXCOORD1;
#endif
};

struct VSOutput
{
	float4 Position : SV_Position;
#if MP_ALPHA_MASK
	[[vk::location(0)]] float2 UV0 : TEXCOORD0;
	[[vk::location(1)]] float2 UV1 : TEXCOORD1;
#endif
};

VSOutput MainVS(VSInput input)
{
	VSOutput output;
	output.Position = mul(g_Shadow.WorldShadowViewProjection, float4(input.Position, 1.0));
#if MP_ALPHA_MASK
	output.UV0 = input.UV0;
	output.UV1 = input.UV1;
#endif
	return output;
}

#if MP_ALPHA_MASK
void MainPS(VSOutput input)
{
	if (MaterialAlpha(input.UV0, input.UV1, 1.0) < g_Material.AlphaCutoff)
		discard;
}
#endif
