#ifndef MP_MESH_VERTEX_HLSLI
#define MP_MESH_VERTEX_HLSLI

// Transforms of the engine's mesh vertex (Docs/Design/SceneRenderer.md §6.3) by its instance's world
// matrix (Docs/Design/Instancing.md §3); the C++ input layouts (RendererContext) use MeshVertexInput's
// order. Needs SceneBindings.hlsli with MP_BIND_VIEW (g_View, g_Draw and the instance buffers).

#include "MeshVaryings.hlsli"
#include "MeshInstances.hlsli"

// The instance of a vertex of this draw.
uint DrawInstanceIndex(uint instanceID)
{
	return LoadInstanceIndex(g_Draw.FirstInstance, instanceID);
}

// The world position and clip position of a vertex. `precise`: the prepass and the forward pass
// must compute bit-identical depths (the forward pass tests GreaterEqual without writing depth).
void TransformPosition(InstanceData instance, float3 position, out float3 worldPosition, out float4 clipPosition)
{
	precise float3 world = InstanceWorldPosition(instance, position);
	precise float4 clip = mul(g_View.ViewProjection, float4(world, 1.0));
	worldPosition = world;
	clipPosition = clip;
}

float3 TransformNormal(InstanceData instance, float3 normal)
{
	return TransformNormalWith(InstanceWorldLinear(instance), InstanceMirror(instance), normal);
}

// The varyings of a mesh vertex for surface-evaluating passes (the forward pass, masked prepass draws).
MeshVaryings TransformMeshVertex(MeshVertexInput input, uint instanceID)
{
	const uint index = DrawInstanceIndex(instanceID);
	const InstanceData instance = LoadInstance(index);
	const float3x3 world = InstanceWorldLinear(instance);
	const float mirror = InstanceMirror(instance);
	MeshVaryings output;
	TransformPosition(instance, input.Position, output.WorldPosition, output.Position);
	output.Normal = TransformNormalWith(world, mirror, input.Normal);
	output.Tangent = TransformTangentWith(world, mirror, input.Tangent);
	output.UV0 = input.UV0;
	output.UV1 = input.UV1;
	output.Color = input.Color;
	output.InstanceIndex = index;
	return output;
}

#endif
