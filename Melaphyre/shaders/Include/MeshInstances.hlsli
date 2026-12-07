#ifndef MP_MESH_INSTANCES_HLSLI
#define MP_MESH_INSTANCES_HLSLI

// Mesh instances (Docs/Design/Instancing.md §3): every scene pass that draws meshes (depth, shadows,
// forward, transparent, the editor's mesh overlays) reads its objects from the frame's instance buffer.
// A draw covers InstanceCount instances whose indices into g_Instances are
// g_InstanceIndices[FirstInstance + SV_InstanceID]; FirstInstance comes from the draw's push constants.
// Both buffers sit in space 1 at t9 and t10 in every layout that declares them (view, view-lite, shadow,
// overlay), so this file declares them for all of those passes.

#include "ShaderInterop/DrawConstants.h"

StructuredBuffer<InstanceData> g_Instances : register(t9, space1);
StructuredBuffer<uint> g_InstanceIndices : register(t10, space1);

// The g_Instances index of a draw's instance.
uint LoadInstanceIndex(uint firstInstance, uint instanceID)
{
	return g_InstanceIndices[firstInstance + instanceID];
}

InstanceData LoadInstance(uint index)
{
	return g_Instances[index];
}

// The world position of an object-space point. `precise`: the prepass, the forward pass and the mesh
// overlays must compute bit-identical depths (they test GreaterEqual against the prepass without
// writing depth).
float3 InstanceWorldPosition(InstanceData instance, float3 position)
{
	precise float4 local = float4(position, 1.0);
	precise float3 world = float3(dot(instance.WorldRow0, local), dot(instance.WorldRow1, local), dot(instance.WorldRow2, local));
	return world;
}

// The linear part of the world matrix (rows), for normals and tangents.
float3x3 InstanceWorldLinear(InstanceData instance)
{
	return float3x3(instance.WorldRow0.xyz, instance.WorldRow1.xyz, instance.WorldRow2.xyz);
}

// The entity's world position (the matrix's translation).
float3 InstanceOrigin(InstanceData instance)
{
	return float3(instance.WorldRow0.w, instance.WorldRow1.w, instance.WorldRow2.w);
}

// -1 when the world transform mirrors (sign of its determinant, decided on the CPU), else 1.
float InstanceMirror(InstanceData instance)
{
	return (instance.Flags & InstanceFlagMirrored) != 0 ? -1.0 : 1.0;
}

// The LOD level the instance was drawn with + 1 (0: not in a LOD group).
uint InstanceLODLevel(InstanceData instance)
{
	return (instance.Flags >> InstanceLODShift) & InstanceLODMask;
}

#endif
