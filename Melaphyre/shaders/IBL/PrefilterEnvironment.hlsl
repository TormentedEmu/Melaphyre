// GGX prefiltering of the radiance cube (Docs/Design/SceneRenderer.md §14.1 step 4), one face and mip
// per pass, N = V = the texel direction, with filtered importance sampling (Colbert & Krivanek 2007).

#include "BRDF.hlsli"
#include "CubeMap.hlsli"
#include "Sampling.hlsli"
#include "ShaderInterop/PassConstants.h"

TextureCube<float4> g_Radiance : register(t0, space0);
SamplerState g_LinearClamp : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<IBLConstants> g_IBL;

float4 MainPS(float4 position : SV_Position) : SV_Target0
{
	const float s = 2.0 * position.x / g_IBL.FaceSize - 1.0;
	const float t = 2.0 * position.y / g_IBL.FaceSize - 1.0;
	const float3 N = normalize(CubeFaceDirection(g_IBL.Face, s, t));
	const float alpha = max(g_IBL.PerceptualRoughness * g_IBL.PerceptualRoughness, 1e-4);

	float3 sum = float3(0.0, 0.0, 0.0);
	float weight = 0.0;
	for (uint i = 0; i < g_IBL.SampleCount; ++i)
	{
		const float3 H = TangentToWorld(ImportanceSampleGGX(Hammersley(i, g_IBL.SampleCount), alpha), N);
		const float3 L = 2.0 * dot(N, H) * H - N;
		const float NoL = dot(N, L);
		if (NoL > 0.0)
		{
			const float pdf = D_GGX(saturate(dot(N, H)), alpha) * 0.25;
			const float lod = 0.5 * log2(1.0 / (g_IBL.SampleCount * pdf * g_IBL.SourceTexelSolidAngle + 1e-12)) + 1.0;
			sum += g_Radiance.SampleLevel(g_LinearClamp, L, clamp(lod, 0.0, g_IBL.SourceMipCount - 1.0)).rgb * NoL;
			weight += NoL;
		}
	}
	return float4(min(sum / max(weight, 1e-6), 65504.0), 1.0);
}
