// Signed-distance-field text (Docs/Design/SceneRenderer.md §16.1). One instance per glyph quad (6
// vertices). Screen space (overlay pass): pixel positions, sRGB colours blended in display space.
// World space (transparent pass, MP_WORLD_SPACE=1): the entity's local XY plane, colours converted to
// linear for the HDR target.

#include "ColorSpace.hlsli"
#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/ViewConstants.h"

#ifndef MP_WORLD_SPACE
	#define MP_WORLD_SPACE 0
#endif

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
StructuredBuffer<TextGlyph> g_Glyphs : register(t0, space1);
Texture2D<float> g_FontAtlas : register(t1, space1);
SamplerState g_LinearClamp : register(s0, space1);
[[vk::push_constant]] ConstantBuffer<TextDrawConstants> g_Text;

#if MP_WORLD_SPACE
	#include "Fog.hlsli"
#endif

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
	[[vk::location(1)]] float4 Color : COLOR0;
#if MP_WORLD_SPACE
	[[vk::location(2)]] float3 WorldPosition : TEXCOORD1;
#endif
};

VSOutput MainVS(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	static const float2 corners[6] = { float2(0, 0), float2(1, 0), float2(1, 1), float2(0, 0), float2(1, 1), float2(0, 1) };
	const TextGlyph glyph = g_Glyphs[g_Text.FirstGlyph + instanceID];
	const float2 corner = corners[vertexID];
	const float2 position = lerp(glyph.Rect.xy, glyph.Rect.zw, corner);

	VSOutput output;
	output.UV = lerp(glyph.UVRect.xy, glyph.UVRect.zw, corner);
	const float4 color = float4(glyph.Color & 0xFF, (glyph.Color >> 8) & 0xFF, (glyph.Color >> 16) & 0xFF, glyph.Color >> 24) / 255.0;
#if MP_WORLD_SPACE
	const float4 world = mul(g_Text.World, float4(position.x, -position.y, 0.0, 1.0));
	output.Position = mul(g_View.ViewProjection, world);
	output.Color = float4(SrgbToLinear(color.rgb), color.a);
	output.WorldPosition = world.xyz;
#else
	output.Position = float4(position.x * g_View.InvViewportSize.x * 2.0 - 1.0, 1.0 - position.y * g_View.InvViewportSize.y * 2.0, 0.0, 1.0);
	output.Color = color;
#endif
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	const float edge = 128.0 / 255.0; // the atlas's glyph edge (Assets: onedge value 128)
	const float distance = g_FontAtlas.SampleLevel(g_LinearClamp, input.UV, 0.0);
	const float width = max(fwidth(distance), 1e-5) * 0.7;
	const float alpha = smoothstep(edge - width, edge + width, distance);
	if (input.Color.a * alpha <= 0.0)
		discard;
#if MP_WORLD_SPACE
	return float4(ApplyFog(input.Color.rgb, input.WorldPosition), input.Color.a * alpha);
#else
	return float4(input.Color.rgb, input.Color.a * alpha);
#endif
}
