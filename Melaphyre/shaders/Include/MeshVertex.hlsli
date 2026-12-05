#ifndef MP_MESH_VERTEX_HLSLI
#define MP_MESH_VERTEX_HLSLI

// The engine's mesh vertex (Docs/Design/SceneRenderer.md §6.3): stream 0 = position, stream 1 =
// normal, tangent, UV0, UV1, colour. NVRHI assigns locations in VertexAttributeDesc order, so every
// input carries its location explicitly; the C++ input layouts (RendererContext) use the same order.
// Needs SceneBindings.hlsli (g_View, g_Draw).

struct MeshVertexInput
{
	[[vk::location(0)]] float3 Position : POSITION;
	[[vk::location(1)]] float3 Normal : NORMAL;
	[[vk::location(2)]] float4 Tangent : TANGENT;
	[[vk::location(3)]] float2 UV0 : TEXCOORD0;
	[[vk::location(4)]] float2 UV1 : TEXCOORD1;
	[[vk::location(5)]] float4 Color : COLOR0;
};

// The world position and clip position of a vertex. `precise`: the prepass and the forward pass
// must compute bit-identical depths (the forward pass tests GreaterEqual without writing depth).
void TransformPosition(float3 position, out float3 worldPosition, out float4 clipPosition)
{
	precise float4 world = mul(g_Draw.World, float4(position, 1.0));
	precise float4 clip = mul(g_View.ViewProjection, world);
	worldPosition = world.xyz;
	clipPosition = clip;
}

// Normals go through the cofactor matrix (the inverse transpose up to scale), which handles
// non-uniform and negative scale.
float3 TransformNormal(float3 normal)
{
	const float3x3 m = (float3x3)g_Draw.World;
	const float3x3 cofactor = float3x3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1]));
	const float mirror = (g_Draw.DrawFlags & DrawFlagMirrored) != 0 ? -1.0 : 1.0;
	// m's rows are r0..r2 (mul(m, v) = M v); the rows of `cofactor` are det(M) times the rows of
	// transpose(inverse(M)), so mul(cofactor, normal) * sign(det) is the transformed normal direction.
	return normalize(mul(cofactor, normal) * mirror + 1e-12);
}

// The normal and tangent frame; a mirrored transform flips the bitangent sign.
void TransformTangentFrame(float3 normal, float4 tangent, out float3 worldNormal, out float4 worldTangent)
{
	const float3x3 m = (float3x3)g_Draw.World;
	const float mirror = (g_Draw.DrawFlags & DrawFlagMirrored) != 0 ? -1.0 : 1.0;
	worldNormal = TransformNormal(normal);
	worldTangent = float4(normalize(mul(m, tangent.xyz) + 1e-12), tangent.w * mirror);
}

#endif
