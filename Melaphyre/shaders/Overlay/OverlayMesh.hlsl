// Mesh overlays of the editor (Docs/Design/SceneRenderer.md §16.4, §16.6): MaskPS writes the selection
// mask value (Color.x, blended with Max), WireframePS a constant colour. The vertex transform matches the
// prepass bit for bit (`precise`), so depth tests against the scene depth are exact.

#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/ViewConstants.h"

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
[[vk::push_constant]] ConstantBuffer<OverlayDrawConstants> g_Overlay;

struct VSOutput
{
	float4 Position : SV_Position;
};

VSOutput MainVS([[vk::location(0)]] float3 position : POSITION)
{
	precise float4 world = mul(g_Overlay.World, float4(position, 1.0));
	precise float4 clip = mul(g_View.ViewProjection, world);
	VSOutput output;
	output.Position = clip;
	return output;
}

float MaskPS(VSOutput input) : SV_Target0
{
	return g_Overlay.Color.x;
}

float4 WireframePS(VSOutput input) : SV_Target0
{
	return g_Overlay.Color;
}
