// The split-sum BRDF lookup table (Docs/Design/SceneRenderer.md §14.2): RG16_FLOAT 128x128, x = NoV,
// y = perceptual roughness. A = E[(1 - Fc) Gv], B = E[Fc Gv] with Fc = (1 - VoH)^5 and
// Gv = 4 V NoL VoH / NoH over 1024 GGX samples; the single-scattering albedo is f0 A + B.

#include "BRDF.hlsli"
#include "Sampling.hlsli"

static const uint BRDFLutSampleCount = 1024;
static const float BRDFLutSize = 128.0;

float2 IntegrateBRDF(float NoV, float perceptualRoughness)
{
	const float alpha = perceptualRoughness * perceptualRoughness;
	const float3 V = float3(sqrt(saturate(1.0 - NoV * NoV)), 0.0, NoV);
	float a = 0.0;
	float b = 0.0;
	for (uint i = 0; i < BRDFLutSampleCount; ++i)
	{
		const float3 H = ImportanceSampleGGX(Hammersley(i, BRDFLutSampleCount), alpha);
		const float3 L = 2.0 * dot(V, H) * H - V;
		const float NoL = saturate(L.z);
		const float NoH = saturate(H.z);
		const float VoH = saturate(dot(V, H));
		if (NoL > 0.0)
		{
			const float visibility = V_SmithGGXCorrelated(NoV, NoL, alpha);
			const float gv = 4.0 * visibility * NoL * VoH / max(NoH, 1e-6);
			const float fc = pow(1.0 - VoH, 5.0);
			a += (1.0 - fc) * gv;
			b += fc * gv;
		}
	}
	return float2(a, b) / BRDFLutSampleCount;
}

float2 MainPS(float4 position : SV_Position) : SV_Target0
{
	const float NoV = position.x / BRDFLutSize;
	const float perceptualRoughness = position.y / BRDFLutSize;
	return IntegrateBRDF(NoV, perceptualRoughness);
}
