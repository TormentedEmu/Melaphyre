// GPU skinning (Docs/Design/Animation.md §8): one thread per vertex blends its four joint matrices and
// writes the skinned position and attribute stream of a SkinnedMeshRenderer into the instance's vertex
// buffers, which every pass then draws like a static mesh.
//
// Inputs, per vertex: the bind-pose position (float3) and attributes (52 bytes: float3 normal, float4
// tangent, float2 uv0, float2 uv1, half4 colour), and the skin (16 bytes: four u16 joints, four unorm16
// weights). The joints' matrices come from the frame's buffer at JointOffset.

#include "ShaderInterop/SkinningConstants.h"

ByteAddressBuffer g_Positions : register(t0, space0);
ByteAddressBuffer g_Attributes : register(t1, space0);
ByteAddressBuffer g_Skin : register(t2, space0);
StructuredBuffer<SkinMatrix> g_Joints : register(t3, space0);
RWByteAddressBuffer g_SkinnedPositions : register(u0, space0);
RWByteAddressBuffer g_SkinnedAttributes : register(u1, space0);
[[vk::push_constant]] ConstantBuffer<SkinningConstants> g_Constants;

static const uint PositionStride = 12;
static const uint AttributeStride = 52;
static const uint SkinStride = 16;

float3x4 LoadJoint(uint joint)
{
	// Clamped: a mesh paired with a smaller skeleton never reads another instance's matrices.
	const SkinMatrix m = g_Joints[g_Constants.JointOffset + min(joint, g_Constants.JointCount - 1)];
	return float3x4(m.Row0, m.Row1, m.Row2);
}

[numthreads(64, 1, 1)]
void CSMain(uint3 dispatchID : SV_DispatchThreadID)
{
	const uint vertex = g_Constants.BaseVertex + dispatchID.x;
	if (vertex >= g_Constants.VertexCount)
		return;

	const uint4 skin = g_Skin.Load4(vertex * SkinStride);
	const uint4 joints = uint4(skin.x & 0xFFFFu, skin.x >> 16, skin.y & 0xFFFFu, skin.y >> 16);
	const float4 weights = float4(skin.z & 0xFFFFu, skin.z >> 16, skin.w & 0xFFFFu, skin.w >> 16) * (1.0 / 65535.0);
	const float weightSum = weights.x + weights.y + weights.z + weights.w;
	float3x4 skinning = LoadJoint(joints.x);
	if (weightSum > 0.0)
		skinning = (LoadJoint(joints.x) * weights.x + LoadJoint(joints.y) * weights.y + LoadJoint(joints.z) * weights.z + LoadJoint(joints.w) * weights.w) * (1.0 / weightSum);

	const float3 position = asfloat(g_Positions.Load3(vertex * PositionStride));
	g_SkinnedPositions.Store3(vertex * PositionStride, asuint(mul(skinning, float4(position, 1.0))));

	// Normals by the cofactor matrix (the inverse transpose times the determinant), which stays right
	// under non-uniform scale; its sign follows the determinant so mirroring keeps normals outward.
	const float3 r0 = skinning[0].xyz;
	const float3 r1 = skinning[1].xyz;
	const float3 r2 = skinning[2].xyz;
	const float determinant = dot(r0, cross(r1, r2));
	const float handedness = determinant < 0.0 ? -1.0 : 1.0;
	const uint base = vertex * AttributeStride;
	const float3 normal = asfloat(g_Attributes.Load3(base));
	const float4 tangent = asfloat(g_Attributes.Load4(base + 12));
	float3 skinnedNormal = float3(dot(cross(r1, r2), normal), dot(cross(r2, r0), normal), dot(cross(r0, r1), normal)) * handedness;
	float3 skinnedTangent = float3(dot(r0, tangent.xyz), dot(r1, tangent.xyz), dot(r2, tangent.xyz));
	const float normalLength = length(skinnedNormal);
	const float tangentLength = length(skinnedTangent);
	skinnedNormal = normalLength > 1e-20 ? skinnedNormal / normalLength : normal;
	skinnedTangent = tangentLength > 1e-20 ? skinnedTangent / tangentLength : tangent.xyz;

	g_SkinnedAttributes.Store3(base, asuint(skinnedNormal));
	g_SkinnedAttributes.Store4(base + 12, asuint(float4(skinnedTangent, tangent.w * handedness)));
	// UV0, UV1 and colour are copied unchanged.
	g_SkinnedAttributes.Store4(base + 28, g_Attributes.Load4(base + 28));
	g_SkinnedAttributes.Store2(base + 44, g_Attributes.Load2(base + 44));
}
