// Depth + normal (+ entity ID) prepass (Docs/Design/SceneRenderer.md §11, pass 2). Writes the
// octahedral view-space vertex normal (not normal-mapped: less noise for GTAO; flipped for back faces)
// and, with MP_WRITE_PICK_ID=1, the draw's pick ID. MP_ALPHA_MASK=1 evaluates the surface (the
// material's, or a user surface shader's with MP_CUSTOM_SURFACE=1) and discards below the cutoff; those
// draws read the full mesh vertex and the frame constants (Docs/Design/Materials.md §3).

#ifndef MP_ALPHA_MASK
	#define MP_ALPHA_MASK 0
#endif
#ifndef MP_WRITE_PICK_ID
	#define MP_WRITE_PICK_ID 0
#endif

#define MP_BIND_VIEW
#if MP_ALPHA_MASK
	#define MP_SURFACE_PASS MP_SURFACE_PASS_DEPTH
	#define MP_BIND_FRAME
	#define MP_BIND_MATERIAL
#endif
#include "SceneBindings.hlsli"
#include "MeshVertex.hlsli"
#include "Octahedral.hlsli"
#if MP_ALPHA_MASK
	#include "MaterialSampling.hlsli"
	#include "Surface.hlsli"
#endif

#if MP_ALPHA_MASK
typedef MeshVaryings VSOutput;

// VertexLayout::Full.
VSOutput MainVS(MeshVertexInput input)
{
	return TransformMeshVertex(input);
}
#else
struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float3 ViewNormal : NORMAL;
};

// VertexLayout::PositionNormal.
struct PrepassVertexInput
{
	[[vk::location(0)]] float3 Position : POSITION;
	[[vk::location(1)]] float3 Normal : NORMAL;
};

VSOutput MainVS(PrepassVertexInput input)
{
	VSOutput output;
	float3 worldPosition;
	TransformPosition(input.Position, worldPosition, output.Position);
	output.ViewNormal = mul((float3x3)g_View.View, TransformNormal(input.Normal));
	return output;
}
#endif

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
	const SurfaceInput surfaceInput = MakeSurfaceInput(input, isFrontFace, MatrixOrigin(g_Draw.World));
	if (EvaluateSurface(surfaceInput).Alpha < g_Material.AlphaCutoff)
		discard;
	// The vertex normal, already flipped for back faces.
	const float3 normal = normalize(mul((float3x3)g_View.View, surfaceInput.Normal) + 1e-12);
#else
	float3 normal = normalize(input.ViewNormal + 1e-12);
	if (!isFrontFace)
		normal = -normal;
#endif

	PSOutput output;
	output.Normal = EncodeOctahedral(normal);
#if MP_WRITE_PICK_ID
	output.PickID = g_Draw.PickID;
#endif
	return output;
}
