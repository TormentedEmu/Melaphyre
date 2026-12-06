#ifndef MP_BRDF_HLSLI
#define MP_BRDF_HLSLI

#include "Common.hlsli"

// Cook-Torrance with GGX, height-correlated Smith visibility and Schlick Fresnel; Lambert diffuse,
// Burley with MP_DIFFUSE_BURLEY=1 (Docs/Design/SceneRenderer.md §12.1). alpha = perceptual roughness^2.

#ifndef MP_DIFFUSE_BURLEY
	#define MP_DIFFUSE_BURLEY 0
#endif

static const float MinPerceptualRoughness = 0.045;

float D_GGX(float NoH, float alpha)
{
	const float a2 = alpha * alpha;
	const float f = (NoH * a2 - NoH) * NoH + 1.0;
	return a2 / (MP_PI * f * f);
}

// Heitz 2014; equals G / (4 NoL NoV).
float V_SmithGGXCorrelated(float NoV, float NoL, float alpha)
{
	const float a2 = alpha * alpha;
	const float ggxV = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
	const float ggxL = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
	return 0.5 / max(ggxV + ggxL, 1e-7);
}

float3 F_Schlick(float VoH, float3 f0)
{
	const float f = pow(1.0 - VoH, 5.0);
	return f0 + (1.0 - f0) * f;
}

float Fd_Burley(float NoV, float NoL, float LoH, float alpha)
{
	const float f90 = 0.5 + 2.0 * alpha * LoH * LoH;
	const float lightScatter = 1.0 + (f90 - 1.0) * pow(1.0 - NoL, 5.0);
	const float viewScatter = 1.0 + (f90 - 1.0) * pow(1.0 - NoV, 5.0);
	return lightScatter * viewScatter / MP_PI;
}

struct ShadingSurface
{
	float3 Position;           // world
	float3 N;                  // shading normal (world, unit)
	float3 GeometricNormal;    // interpolated vertex normal (world, unit), for shadow offsets
	float3 V;                  // towards the eye (unit)
	float3 DiffuseColor;       // baseColor * (1 - metallic)
	float3 F0;                 // lerp(0.04, baseColor, metallic)
	float PerceptualRoughness;
	float Alpha;
	float NoV;
	float2 DFG;                // BRDF LUT (A, B)
	float3 EnergyCompensation; // multiple-scattering compensation of the specular lobe
	float Occlusion;           // min(material occlusion, ambient occlusion); indirect light only
	float ViewDepth;           // distance along the camera axis
	float2 Pixel;              // SV_Position.xy
};

// The radiance a light contributes, given L (towards the light) and the incoming radiance.
float3 EvaluateDirectLight(ShadingSurface s, float3 L, float3 radiance)
{
	const float3 H = normalize(s.V + L);
	const float NoL = saturate(dot(s.N, L));
	const float NoH = saturate(dot(s.N, H));
	const float LoH = saturate(dot(L, H));
	const float3 specular = D_GGX(NoH, s.Alpha) * V_SmithGGXCorrelated(s.NoV, NoL, s.Alpha) * F_Schlick(LoH, s.F0);
#if MP_DIFFUSE_BURLEY
	const float3 diffuse = s.DiffuseColor * Fd_Burley(s.NoV, NoL, LoH, s.Alpha);
#else
	const float3 diffuse = s.DiffuseColor / MP_PI;
#endif
	return (diffuse + specular * s.EnergyCompensation) * radiance * NoL;
}

#endif
