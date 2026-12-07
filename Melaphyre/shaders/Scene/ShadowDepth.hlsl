// Shadow-map depth (Docs/Design/SceneRenderer.md §11, pass 1): opaque casters write depth only (no
// pixel shader); alpha-masked casters (MP_ALPHA_MASK=1) evaluate the surface (the material's, or a user
// surface shader's with MP_CUSTOM_SURFACE=1) and discard below the material's cutoff. Masked draws read
// the full mesh vertex, the frame constants and the world matrix (Docs/Design/Materials.md §3).

#include "ShaderInterop/DrawConstants.h"

#ifndef MP_ALPHA_MASK
	#define MP_ALPHA_MASK 0
#endif

[[vk::push_constant]] ConstantBuffer<ShadowDrawConstants> g_Shadow;

#if MP_ALPHA_MASK
	#define MP_SURFACE_PASS MP_SURFACE_PASS_SHADOW
	#define MP_BIND_FRAME
	#define MP_BIND_MATERIAL
	#include "SceneBindings.hlsli"
	#include "MeshVaryings.hlsli"
	#include "MaterialSampling.hlsli"
	#include "Surface.hlsli"

// VertexLayout::Full.
MeshVaryings MainVS(MeshVertexInput input)
{
	const float3x3 world = (float3x3)g_Shadow.World;
	const float mirror = determinant(world) < 0.0 ? -1.0 : 1.0;
	MeshVaryings output;
	output.Position = mul(g_Shadow.WorldShadowViewProjection, float4(input.Position, 1.0));
	output.WorldPosition = mul(g_Shadow.World, float4(input.Position, 1.0)).xyz;
	output.Normal = TransformNormalWith(world, mirror, input.Normal);
	output.Tangent = TransformTangentWith(world, mirror, input.Tangent);
	output.UV0 = input.UV0;
	output.UV1 = input.UV1;
	output.Color = input.Color;
	return output;
}

void MainPS(MeshVaryings input, bool isFrontFace : SV_IsFrontFace)
{
	const SurfaceInput surfaceInput = MakeSurfaceInput(input, isFrontFace, MatrixOrigin(g_Shadow.World));
	if (EvaluateSurface(surfaceInput).Alpha < g_Material.AlphaCutoff)
		discard;
}
#else
// VertexLayout::PositionOnly.
struct VSInput
{
	[[vk::location(0)]] float3 Position : POSITION;
};

float4 MainVS(VSInput input) : SV_Position
{
	return mul(g_Shadow.WorldShadowViewProjection, float4(input.Position, 1.0));
}
#endif
