// Depth + normal (+ entity ID) prepass (Docs/Design/SceneRenderer.md §11, pass 2). Writes the
// octahedral view-space vertex normal (not normal-mapped: less noise for GTAO; flipped for back faces)
// and, with MP_WRITE_PICK_ID=1, the draw's pick ID. MP_ALPHA_MASK=1 discards below the cutoff.

#ifndef MP_ALPHA_MASK
	#define MP_ALPHA_MASK 0
#endif
#ifndef MP_WRITE_PICK_ID
	#define MP_WRITE_PICK_ID 0
#endif

#define MP_BIND_VIEW
#if MP_ALPHA_MASK
	#define MP_BIND_MATERIAL
#endif
#include "SceneBindings.hlsli"
#include "MeshVertex.hlsli"
#include "Octahedral.hlsli"
#if MP_ALPHA_MASK
	#include "MaterialSampling.hlsli"
#endif

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float3 ViewNormal : NORMAL;
#if MP_ALPHA_MASK
	[[vk::location(1)]] float2 UV0 : TEXCOORD0;
	[[vk::location(2)]] float2 UV1 : TEXCOORD1;
	[[vk::location(3)]] float VertexAlpha : COLOR0;
#endif
};

// VertexLayout::PositionNormal, or PositionNormalUVColor for masked materials.
struct PrepassVertexInput
{
	[[vk::location(0)]] float3 Position : POSITION;
	[[vk::location(1)]] float3 Normal : NORMAL;
#if MP_ALPHA_MASK
	[[vk::location(2)]] float2 UV0 : TEXCOORD0;
	[[vk::location(3)]] float2 UV1 : TEXCOORD1;
	[[vk::location(4)]] float4 Color : COLOR0;
#endif
};

VSOutput MainVS(PrepassVertexInput input)
{
	VSOutput output;
	float3 worldPosition;
	TransformPosition(input.Position, worldPosition, output.Position);
	output.ViewNormal = mul((float3x3)g_View.View, TransformNormal(input.Normal));
#if MP_ALPHA_MASK
	output.UV0 = input.UV0;
	output.UV1 = input.UV1;
	output.VertexAlpha = input.Color.a;
#endif
	return output;
}

struct PSOutput
{
	float2 Normal : SV_Target0;
#if MP_WRITE_PICK_ID
	uint PickID : SV_Target1;
#endif
};

PSOutput MainPS(VSOutput input, bool isFrontFace : SV_IsFrontFace)
{
#if MP_ALPHA_MASK
	if (MaterialAlpha(input.UV0, input.UV1, input.VertexAlpha) < g_Material.AlphaCutoff)
		discard;
#endif
	float3 normal = normalize(input.ViewNormal + 1e-12);
	if (!isFrontFace)
		normal = -normal;

	PSOutput output;
	output.Normal = EncodeOctahedral(normal);
#if MP_WRITE_PICK_ID
	output.PickID = g_Draw.PickID;
#endif
	return output;
}
