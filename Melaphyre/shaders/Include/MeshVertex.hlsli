#ifndef MP_MESH_VERTEX_HLSLI
#define MP_MESH_VERTEX_HLSLI

// Transforms of the engine's mesh vertex (Docs/Design/SceneRenderer.md §6.3) by the draw's world matrix;
// the C++ input layouts (RendererContext) use MeshVertexInput's order. Needs SceneBindings.hlsli
// (g_View, g_Draw).

#include "MeshVaryings.hlsli"

// The world position and clip position of a vertex. `precise`: the prepass and the forward pass
// must compute bit-identical depths (the forward pass tests GreaterEqual without writing depth).
void TransformPosition(float3 position, out float3 worldPosition, out float4 clipPosition)
{
	precise float4 world = mul(g_Draw.World, float4(position, 1.0));
	precise float4 clip = mul(g_View.ViewProjection, world);
	worldPosition = world.xyz;
	clipPosition = clip;
}

float3 TransformNormal(float3 normal)
{
	const float mirror = (g_Draw.DrawFlags & DrawFlagMirrored) != 0 ? -1.0 : 1.0;
	return TransformNormalWith((float3x3)g_Draw.World, mirror, normal);
}

// The normal and tangent frame; a mirrored transform flips the bitangent sign.
void TransformTangentFrame(float3 normal, float4 tangent, out float3 worldNormal, out float4 worldTangent)
{
	const float mirror = (g_Draw.DrawFlags & DrawFlagMirrored) != 0 ? -1.0 : 1.0;
	worldNormal = TransformNormalWith((float3x3)g_Draw.World, mirror, normal);
	worldTangent = TransformTangentWith((float3x3)g_Draw.World, mirror, tangent);
}

// The varyings of a mesh vertex for surface-evaluating passes (the forward pass, masked prepass draws).
MeshVaryings TransformMeshVertex(MeshVertexInput input)
{
	MeshVaryings output;
	TransformPosition(input.Position, output.WorldPosition, output.Position);
	TransformTangentFrame(input.Normal, input.Tangent, output.Normal, output.Tangent);
	output.UV0 = input.UV0;
	output.UV1 = input.UV1;
	output.Color = input.Color;
	return output;
}

#endif
