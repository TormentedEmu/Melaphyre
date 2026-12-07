#ifndef MP_LIGHTING_HLSLI
#define MP_LIGHTING_HLSLI

// Direct lighting from the per-view light buffer (Docs/Design/SceneRenderer.md §12.2) and image-based
// lighting from the sky light (§14). Needs SceneBindings.hlsli with MP_BIND_FRAME and MP_BIND_LIGHTING.

#include "BRDF.hlsli"
#include "CubeMap.hlsli"
#include "Shadows.hlsli"

// KHR_lights_punctual's recommended range window: saturate(1 - (d / range)^4)^2.
float DistanceWindow(float distanceSquared, float range)
{
	const float ratio2 = distanceSquared / max(range * range, 1e-8);
	const float window = saturate(1.0 - ratio2 * ratio2);
	return window * window;
}

float3 EvaluateLights(ShadingSurface s, bool receiveShadows)
{
	float3 result = float3(0.0, 0.0, 0.0);
	const float2x2 rotation = RotationMatrix(2.0 * MP_PI * InterleavedGradientNoise(s.Pixel));
	const bool shadows = receiveShadows && (g_View.ViewFlags & ViewFlagShadows) != 0;

	for (uint index = 0; index < g_View.LightCount; ++index)
	{
		const LightData light = g_Lights[index];
		const uint type = light.TypeAndShadow & 0xFFu;
		const uint shadowSlot = light.TypeAndShadow >> 8;

		float3 L;
		float3 radiance;
		if (type == LightTypeDirectional)
		{
			L = -light.Direction;
			radiance = light.Color;
		}
		else
		{
			const float3 toLight = light.Position - s.Position;
			const float distanceSquared = dot(toLight, toLight);
			L = toLight * rsqrt(max(distanceSquared, 1e-8));
			radiance = light.Color * (DistanceWindow(distanceSquared, light.Range) / max(distanceSquared, 1e-4));
			if (type == LightTypeSpot)
			{
				const float angular = saturate(dot(light.Direction, -L) * light.SpotScale + light.SpotOffset);
				radiance *= angular * angular;
			}
		}
		if (dot(s.N, L) <= 0.0 || all(radiance <= 0.0))
			continue;

		float lit = 1.0;
		if (shadows)
		{
			if (type == LightTypeDirectional)
			{
				if (index == g_View.ShadowedDirectionalLight)
					lit = DirectionalShadow(s, light, L, rotation);
			}
			else if (shadowSlot != 0)
			{
				const ShadowData shadow = g_ShadowData[shadowSlot - 1];
				lit = type == LightTypeSpot ? SpotShadow(s, light, L, shadow, rotation) : PointShadow(s, light, L, shadow, rotation);
			}
		}
		result += EvaluateDirectLight(s, L, radiance * lit);
	}
	return result;
}

// --- Image-based lighting ----------------------------------------------------------------------------

// Irradiance from the SH9 radiance coefficients (Ramamoorthi & Hanrahan 2001, cosine-lobe factors folded
// in). `n` is already in the environment's frame.
float3 EnvironmentIrradiance(float3 n)
{
	const float3 e = g_EnvironmentSH[0].rgb * 0.886227
		+ g_EnvironmentSH[1].rgb * (1.023328 * n.y)
		+ g_EnvironmentSH[2].rgb * (1.023328 * n.z)
		+ g_EnvironmentSH[3].rgb * (1.023328 * n.x)
		+ g_EnvironmentSH[4].rgb * (0.858086 * n.x * n.y)
		+ g_EnvironmentSH[5].rgb * (0.858086 * n.y * n.z)
		+ g_EnvironmentSH[6].rgb * (0.247708 * (3.0 * n.z * n.z - 1.0))
		+ g_EnvironmentSH[7].rgb * (0.858086 * n.x * n.z)
		+ g_EnvironmentSH[8].rgb * (0.429043 * (n.x * n.x - n.y * n.y));
	return max(e, 0.0);
}

// Multi-bounce ambient occlusion (Jimenez et al. 2016).
float3 MultiBounce(float visibility, float3 albedo)
{
	const float3 a = 2.0404 * albedo - 0.3324;
	const float3 b = -4.7951 * albedo + 0.6417;
	const float3 c = 2.7552 * albedo + 0.6903;
	return max(visibility, ((visibility * a + b) * visibility + c) * visibility);
}

// Specular occlusion from ambient occlusion (Lagarde & de Rousiers 2014).
float SpecularOcclusion(float NoV, float visibility, float alpha)
{
	return saturate(pow(NoV + visibility, exp2(-16.0 * alpha - 1.0)) - 1.0 + visibility);
}

float3 EvaluateEnvironment(ShadingSurface s)
{
	if ((g_View.ViewFlags & ViewFlagEnvironment) == 0)
		return float3(0.0, 0.0, 0.0);

	const float rotation = -g_View.EnvironmentRotation;
	const float3 n = RotateAboutY(s.N, rotation);
	const float3 r = RotateAboutY(reflect(-s.V, s.N), rotation);

	const float3 diffuse = s.DiffuseColor / MP_PI * EnvironmentIrradiance(n) * MultiBounce(s.Occlusion, s.DiffuseColor);
	const float lod = s.PerceptualRoughness * (g_View.PrefilteredMipCount - 1.0);
	const float3 prefiltered = g_PrefilteredEnvironment.SampleLevel(g_LinearClamp, r, lod).rgb;
	const float3 specular = prefiltered * (s.F0 * s.DFG.x + s.DFG.y) * s.EnergyCompensation * SpecularOcclusion(s.NoV, s.Occlusion, s.Alpha);
	return (diffuse + specular) * g_View.EnvironmentIntensity;
}

#endif
