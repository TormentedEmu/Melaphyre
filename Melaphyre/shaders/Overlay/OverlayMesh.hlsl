// Mesh overlays of the editor (Docs/Design/SceneRenderer.md §16.4, §16.6): MaskPS writes the selection
// mask value (Color.x, blended with Max), WireframePS a constant colour, PickVS/PickPS the instance's pick ID
// (renderers drawn with a material override are picked by their geometry, whatever the override's coverage). Draws are instanced like the
// scene passes (Docs/Design/Instancing.md §3), and the vertex transform matches the prepass bit for bit
// (`precise`), so depth tests against the scene depth are exact.

#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/ViewConstants.h"

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
[[vk::push_constant]] ConstantBuffer<OverlayDrawConstants> g_Overlay;

#include "MeshInstances.hlsli"

struct VSOutput
{
	float4 Position : SV_Position;
};

VSOutput MainVS([[vk::location(0)]] float3 position : POSITION, uint instanceID : SV_InstanceID)
{
	const InstanceData instance = LoadInstance(LoadInstanceIndex(g_Overlay.FirstInstance, instanceID));
	precise float3 world = InstanceWorldPosition(instance, position);
	precise float4 clip = mul(g_View.ViewProjection, float4(world, 1.0));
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

struct PickVSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] nointerpolation uint PickID : PICKID;
};

PickVSOutput PickVS([[vk::location(0)]] float3 position : POSITION, uint instanceID : SV_InstanceID)
{
	const InstanceData instance = LoadInstance(LoadInstanceIndex(g_Overlay.FirstInstance, instanceID));
	precise float3 world = InstanceWorldPosition(instance, position);
	precise float4 clip = mul(g_View.ViewProjection, float4(world, 1.0));
	PickVSOutput output;
	output.Position = clip;
	output.PickID = instance.PickID;
	return output;
}

uint PickPS(PickVSOutput input) : SV_Target0
{
	return input.PickID;
}
