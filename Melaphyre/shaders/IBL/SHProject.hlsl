// SH9 projection of the radiance cube (Docs/Design/SceneRenderer.md §14.1 step 5). CSProject: one
// 8x8 group per 8x8 tile of one face of the cube level with faces of SourceFaceSize texels; each
// group writes its partial sums (9 coefficients + the solid-angle weight) to g_Partials. CSReduce:
// one thread adds the partials in a fixed order (deterministic) and normalises by 4 pi / sum(dw).

#include "Common.hlsli"
#include "CubeMap.hlsli"
#include "ShaderInterop/PassConstants.h"

static const uint SHCoefficientCount = 9;
static const uint PartialStride = SHCoefficientCount + 1;

Texture2DArray<float4> g_RadianceFaces : register(t0, space0); // one mip of the radiance cube, 6 slices
RWStructuredBuffer<float4> g_Partials : register(u0, space0);
RWStructuredBuffer<float4> g_Coefficients : register(u1, space0);
[[vk::push_constant]] ConstantBuffer<IBLConstants> g_IBL;

groupshared float4 s_Sums[64][PartialStride];

void EvaluateBasis(float3 d, out float basis[SHCoefficientCount])
{
	basis[0] = 0.282095;
	basis[1] = 0.488603 * d.y;
	basis[2] = 0.488603 * d.z;
	basis[3] = 0.488603 * d.x;
	basis[4] = 1.092548 * d.x * d.y;
	basis[5] = 1.092548 * d.y * d.z;
	basis[6] = 0.315392 * (3.0 * d.z * d.z - 1.0);
	basis[7] = 1.092548 * d.x * d.z;
	basis[8] = 0.546274 * (d.x * d.x - d.y * d.y);
}

[numthreads(8, 8, 1)]
void CSProject(uint3 groupID : SV_GroupID, uint3 threadID : SV_GroupThreadID, uint threadIndex : SV_GroupIndex)
{
	const uint faceSize = g_IBL.SourceFaceSize;
	const uint tilesPerRow = (faceSize + 7) / 8;
	const uint face = groupID.z;
	const uint2 texel = uint2(groupID.x * 8 + threadID.x, groupID.y * 8 + threadID.y);

	[unroll]
	for (uint k = 0; k < PartialStride; ++k)
		s_Sums[threadIndex][k] = float4(0.0, 0.0, 0.0, 0.0);

	if (all(texel < faceSize))
	{
		const float s = 2.0 * (texel.x + 0.5) / faceSize - 1.0;
		const float t = 2.0 * (texel.y + 0.5) / faceSize - 1.0;
		const float3 d = normalize(CubeFaceDirection(face, s, t));
		const float texelSize = 2.0 / faceSize;
		const float solidAngle = texelSize * texelSize / pow(1.0 + s * s + t * t, 1.5);
		const float3 radiance = g_RadianceFaces.Load(int4(texel, face, 0)).rgb;
		float basis[SHCoefficientCount];
		EvaluateBasis(d, basis);
		[unroll]
		for (uint c = 0; c < SHCoefficientCount; ++c)
			s_Sums[threadIndex][c] = float4(radiance * (basis[c] * solidAngle), 0.0);
		s_Sums[threadIndex][SHCoefficientCount] = float4(solidAngle, 0.0, 0.0, 0.0);
	}
	GroupMemoryBarrierWithGroupSync();

	// Tree reduction in a fixed order.
	[unroll]
	for (uint stride = 32; stride > 0; stride >>= 1)
	{
		if (threadIndex < stride)
		{
			[unroll]
			for (uint c = 0; c < PartialStride; ++c)
				s_Sums[threadIndex][c] += s_Sums[threadIndex + stride][c];
		}
		GroupMemoryBarrierWithGroupSync();
	}

	if (threadIndex == 0)
	{
		const uint group = (face * tilesPerRow + groupID.y) * tilesPerRow + groupID.x;
		[unroll]
		for (uint c = 0; c < PartialStride; ++c)
			g_Partials[group * PartialStride + c] = s_Sums[0][c];
	}
}

[numthreads(1, 1, 1)]
void CSReduce()
{
	const uint tilesPerRow = (g_IBL.SourceFaceSize + 7) / 8;
	const uint groupCount = tilesPerRow * tilesPerRow * 6;
	float4 sums[PartialStride];
	[unroll]
	for (uint c = 0; c < PartialStride; ++c)
		sums[c] = float4(0.0, 0.0, 0.0, 0.0);
	for (uint group = 0; group < groupCount; ++group)
	{
		[unroll]
		for (uint k = 0; k < PartialStride; ++k)
			sums[k] += g_Partials[group * PartialStride + k];
	}
	const float normalization = 4.0 * MP_PI / max(sums[SHCoefficientCount].x, 1e-8);
	[unroll]
	for (uint i = 0; i < SHCoefficientCount; ++i)
		g_Coefficients[i] = float4(sums[i].rgb * normalization, 0.0);
}
