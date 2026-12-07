// Shadow-map depth (Docs/Design/SceneRenderer.md §11, pass 1): opaque casters write depth only (no
// pixel shader); alpha-masked casters (MP_ALPHA_MASK=1) evaluate the surface (the material's, or a user
// surface shader's with MP_CUSTOM_SURFACE=1) and discard below the material's cutoff. Masked draws read
// the full mesh vertex and the frame constants (Docs/Design/Materials.md §3). Draws are instanced: the
// instances come from the frame's instance buffers (Docs/Design/Instancing.md §3), the light's
// view-projection from the push constants.

#include "ShaderInterop/DrawConstants.h"

#ifndef MP_ALPHA_MASK
	#define MP_ALPHA_MASK 0
#endif

[[vk::push_constant]] ConstantBuffer<ShadowDrawConstants> g_Shadow;

#include "MeshInstances.hlsli"

#if MP_ALPHA_MASK
	#define MP_SURFACE_PASS MP_SURFACE_PASS_SHADOW
	#define MP_BIND_FRAME
	#define MP_BIND_MATERIAL
	#include "SceneBindings.hlsli"
	#include "MeshVaryings.hlsli"
	#include "MaterialSampling.hlsli"
	#include "Surface.hlsli"

// VertexLayout::Full.
MeshVaryings MainVS(MeshVertexInput input, uint instanceID : SV_InstanceID)
{
	const uint index = LoadInstanceIndex(g_Shadow.FirstInstance, instanceID);
	const InstanceData instance = LoadInstance(index);
	const float3x3 world = InstanceWorldLinear(instance);
	const float mirror = InstanceMirror(instance);
	MeshVaryings output;
	output.WorldPosition = InstanceWorldPosition(instance, input.Position);
	output.Position = mul(g_Shadow.ShadowViewProjection, float4(output.WorldPosition, 1.0));
	output.Normal = TransformNormalWith(world, mirror, input.Normal);
	output.Tangent = TransformTangentWith(world, mirror, input.Tangent);
	output.UV0 = input.UV0;
	output.UV1 = input.UV1;
	output.Color = input.Color;
	output.InstanceIndex = index;
	return output;
}

void MainPS(MeshVaryings input, bool isFrontFace : SV_IsFrontFace)
{
	const SurfaceInput surfaceInput = MakeSurfaceInput(input, isFrontFace, InstanceOrigin(LoadInstance(input.InstanceIndex)));
	if (EvaluateSurface(surfaceInput).Alpha < g_Material.AlphaCutoff)
		discard;
}
#else
// VertexLayout::PositionOnly.
struct VSInput
{
	[[vk::location(0)]] float3 Position : POSITION;
};

float4 MainVS(VSInput input, uint instanceID : SV_InstanceID) : SV_Position
{
	const InstanceData instance = LoadInstance(LoadInstanceIndex(g_Shadow.FirstInstance, instanceID));
	return mul(g_Shadow.ShadowViewProjection, float4(InstanceWorldPosition(instance, input.Position), 1.0));
}
#endif
