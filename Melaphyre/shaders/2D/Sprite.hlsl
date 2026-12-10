// World-space sprites (Docs/Design/UI.md §4.5): one instance per quad (6 vertices), unlit, straight
// alpha blended into the HDR target with the depth test on and depth writes off.

#include "ShaderInterop/Renderer2D.h"
#include "ShaderInterop/ViewConstants.h"

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
StructuredBuffer<SpriteInstance> g_Instances : register(t0, space1);
Texture2D<float4> g_Texture : register(t1, space1);
SamplerState g_Sampler : register(s0, space1);
[[vk::push_constant]] ConstantBuffer<SpriteDrawConstants> g_Draw;

#include "Fog.hlsli"

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
	[[vk::location(1)]] float4 Color : COLOR0;
	[[vk::location(2)]] float3 WorldPosition : TEXCOORD1;
};

VSOutput MainVS(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	static const float2 corners[6] = { float2(0, 0), float2(1, 0), float2(1, 1), float2(0, 0), float2(1, 1), float2(0, 1) };
	const SpriteInstance instance = g_Instances[g_Draw.FirstInstance + instanceID];
	const float2 corner = corners[vertexID];
	const float4 local = float4(corner, 0.0, 1.0);
	const float3 world = float3(dot(instance.Row0, local), dot(instance.Row1, local), dot(instance.Row2, local));

	VSOutput output;
	output.Position = mul(g_View.ViewProjection, float4(world, 1.0));
	output.UV = lerp(instance.UVRect.xy, instance.UVRect.zw, corner);
	output.Color = instance.Color;
	output.WorldPosition = world;
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	const float4 color = g_Texture.Sample(g_Sampler, input.UV) * input.Color;
	if (color.a <= 0.0)
		discard;
	return float4(ApplyFog(color.rgb, input.WorldPosition), color.a);
}
