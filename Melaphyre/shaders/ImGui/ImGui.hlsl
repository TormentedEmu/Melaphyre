// Dear ImGui draw lists (Melaphyre/ImGui/ImGuiRenderer). Colors, the font atlas and user textures are
// display-encoded, so the plain shader blends in display space into a UNORM target, like every ImGui
// backend. MP_IMGUI_SRGB_TARGET=1 is the fallback for sRGB targets: it decodes the final color so
// the hardware's sRGB encode restores it.

#include "Common.hlsli"
#include "ColorSpace.hlsli"

#ifndef MP_IMGUI_SRGB_TARGET
	#define MP_IMGUI_SRGB_TARGET 0
#endif

// Mirrored by ImGuiPushConstants in ImGuiRenderer.cpp.
struct ImGuiPushConstants
{
	float2 Scale;
	float2 Translate;
};

[[vk::push_constant]] ConstantBuffer<ImGuiPushConstants> g_Push;

Texture2D<float4> g_Texture : register(t0, space0);
SamplerState g_Sampler : register(s0, space1);

// Locations follow the order of the renderer's vertex attributes (ImDrawVert: pos, uv, col).
struct VSInput
{
	[[vk::location(0)]] float2 Position : POSITION;
	[[vk::location(1)]] float2 UV : TEXCOORD0;
	[[vk::location(2)]] float4 Color : COLOR0;
};

struct PSInput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float4 Color : COLOR0;
	[[vk::location(1)]] float2 UV : TEXCOORD0;
};

PSInput MainVS(VSInput input)
{
	PSInput output;
	output.Position = float4(input.Position * g_Push.Scale + g_Push.Translate, 0.0, 1.0);
	output.Color = input.Color;
	output.UV = input.UV;
	return output;
}

float4 MainPS(PSInput input) : SV_Target0
{
	float4 color = input.Color * g_Texture.Sample(g_Sampler, input.UV);
#if MP_IMGUI_SRGB_TARGET
	color.rgb = SrgbToLinear(color.rgb);
#endif
	return color;
}
