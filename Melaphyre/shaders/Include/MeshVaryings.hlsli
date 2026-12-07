#ifndef MP_MESH_VARYINGS_HLSLI
#define MP_MESH_VARYINGS_HLSLI

// The engine's mesh vertex and the varyings of draws that evaluate a surface (Docs/Design/Materials.md
// §3.1): the forward pass and the masked prepass and shadow draws, so a surface function sees the same
// inputs in every pass. Stream 0 = position, stream 1 = normal, tangent, UV0, UV1, colour; NVRHI assigns
// locations in VertexAttributeDesc order, so every input carries its location explicitly. No bindings.

struct MeshVertexInput
{
	[[vk::location(0)]] float3 Position : POSITION;
	[[vk::location(1)]] float3 Normal : NORMAL;
	[[vk::location(2)]] float4 Tangent : TANGENT;
	[[vk::location(3)]] float2 UV0 : TEXCOORD0;
	[[vk::location(4)]] float2 UV1 : TEXCOORD1;
	[[vk::location(5)]] float4 Color : COLOR0;
};

struct MeshVaryings
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float3 WorldPosition : POSITION;
	[[vk::location(1)]] float3 Normal : NORMAL;
	[[vk::location(2)]] float4 Tangent : TANGENT;
	[[vk::location(3)]] float2 UV0 : TEXCOORD0;
	[[vk::location(4)]] float2 UV1 : TEXCOORD1;
	[[vk::location(5)]] float4 Color : COLOR0;
	// The object's index into g_Instances (MeshInstances.hlsli): pixel stages read its origin, flags and
	// pick ID there.
	[[vk::location(6)]] nointerpolation uint InstanceIndex : INSTANCE;
};

// Normals go through the cofactor matrix (the inverse transpose up to scale), which handles
// non-uniform and negative scale. m's rows are r0..r2 (mul(m, v) = M v); the rows of `cofactor` are
// det(M) times the rows of transpose(inverse(M)), so mul(cofactor, normal) * sign(det) is the
// transformed normal direction.
float3 TransformNormalWith(float3x3 m, float mirror, float3 normal)
{
	const float3x3 cofactor = float3x3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1]));
	return normalize(mul(cofactor, normal) * mirror + 1e-12);
}

// The tangent direction and sign; a mirrored transform flips the bitangent sign.
float4 TransformTangentWith(float3x3 m, float mirror, float4 tangent)
{
	return float4(normalize(mul(m, tangent.xyz) + 1e-12), tangent.w * mirror);
}

#endif
