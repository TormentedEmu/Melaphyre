#ifndef MP_SHADOWS_HLSLI
#define MP_SHADOWS_HLSLI

// Shadow lookups (Docs/Design/SceneRenderer.md §12.4-12.8): cascaded shadow maps for the main
// directional light, a spot-light atlas and point-light cube maps, all filtered with PCSS (blocker
// search, then a variable-size PCF kernel on a per-pixel rotated Poisson disk).
//
// Depth is reversed-Z everywhere (closer to the light = larger value) and NVRHI's comparison samplers
// always compare LESS: SampleCmp returns 1 where `reference < stored`, i.e. where an occluder lies
// between the light and the receiver. lit = 1 - shadowed. The border (depth 0) never occludes.
//
// Needs SceneBindings.hlsli with MP_BIND_FRAME and MP_BIND_LIGHTING, and BRDF.hlsli (ShadingSurface).

#include "BRDF.hlsli"
#include "Noise.hlsli"
#include "PoissonDisk.hlsli"

// Bias values are authored in metres for a shadow texel of this world size and scale with the
// actual texel size (§12.6).
static const float ShadowReferenceTexelSize = 0.01;
// Light sizes at ShadowSoftness = 1: the sun's angular diameter, a 5 cm local light.
static const float SunAngularDiameterRadians = 0.5 * MP_PI / 180.0;
static const float LocalLightRadius = 0.05;

struct ShadowBiasTerms
{
	float SinTheta;
	float TanTheta;
};

ShadowBiasTerms ComputeShadowBiasTerms(float3 geometricNormal, float3 L)
{
	const float cosTheta = saturate(abs(dot(geometricNormal, L)));
	ShadowBiasTerms terms;
	terms.SinTheta = sqrt(saturate(1.0 - cosTheta * cosTheta));
	terms.TanTheta = min(terms.SinTheta / max(cosTheta, 1e-4), 10.0);
	return terms;
}

// Moves the receiver along its geometric normal towards the light's side.
float3 ApplyNormalOffset(float3 position, float3 geometricNormal, float3 L, float offset)
{
	const float side = dot(geometricNormal, L) >= 0.0 ? 1.0 : -1.0;
	return position + geometricNormal * (offset * side);
}

float PerspectiveShadowDepth(float viewDepth, float nearPlane, float farPlane)
{
	return nearPlane * (farPlane - viewDepth) / ((farPlane - nearPlane) * max(viewDepth, 1e-6));
}

float LinearizePerspectiveShadowDepth(float depth, float nearPlane, float farPlane)
{
	return nearPlane * farPlane / (depth * (farPlane - nearPlane) + nearPlane);
}

// --- Directional: one cascade ----------------------------------------------------------------------

float SampleCascade(ShadingSurface s, LightData light, float3 L, uint cascade, float2x2 rotation)
{
	const float texelWorld = g_View.CascadeTexelWorldSize[cascade];
	const float scale = texelWorld / ShadowReferenceTexelSize;
	const ShadowBiasTerms terms = ComputeShadowBiasTerms(s.GeometricNormal, L);
	const float3 position = ApplyNormalOffset(s.Position, s.GeometricNormal, L, light.ShadowNormalBias * scale * terms.SinTheta);

	const float4 clip = mul(g_View.CascadeViewProjection[cascade], float4(position, 1.0));
	const float2 uv = float2(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5);
	const float depthRange = max(g_View.CascadeDepthRange[cascade], 1e-4);
	const float texelUV = g_View.ShadowMapParams.y;
	const float worldPerUV = texelWorld * g_View.ShadowMapParams.x;
	const float baseBias = light.ShadowBias * scale;
	const float tanHalfAngle = tan(0.5 * SunAngularDiameterRadians * light.ShadowSoftness);

	float filterUV = 1.5 * texelUV;
	if (light.ShadowSoftness > 0.0)
	{
		// 1. Blocker search: occluders are closer to the light (larger depth).
		const float searchUV = clamp(tanHalfAngle * depthRange / worldPerUV, texelUV, 16.0 * texelUV);
		const float searchReference = clip.z + (baseBias + searchUV * worldPerUV * terms.TanTheta) / depthRange;
		float blockerSum = 0.0;
		float blockerCount = 0.0;
		[unroll]
		for (uint i = 0; i < 16; ++i)
		{
			const float2 tap = uv + mul(rotation, PoissonDisk16[i]) * searchUV;
			const float4 depths = g_CascadeShadowMap.GatherRed(g_PointClamp, float3(tap, cascade));
			[unroll]
			for (uint c = 0; c < 4; ++c)
			{
				if (depths[c] > searchReference)
				{
					blockerSum += depths[c];
					blockerCount += 1.0;
				}
			}
		}
		if (blockerCount == 0.0)
			return 1.0;

		// 2. Penumbra width: receiver-to-blocker distance times the tangent of the light's half angle.
		const float blockerDistance = (blockerSum / blockerCount - clip.z) * depthRange;
		filterUV = clamp(blockerDistance * tanHalfAngle / worldPerUV, texelUV, g_View.MaxShadowFilterTexels * texelUV);
	}

	// 3. Filter: bilinear PCF taps; the receiver-plane term grows the bias with the kernel.
	const float reference = clip.z + (baseBias + filterUV * worldPerUV * terms.TanTheta) / depthRange;
	float shadowed = 0.0;
	[unroll]
	for (uint j = 0; j < 32; ++j)
	{
		const float2 tap = uv + mul(rotation, PoissonDisk32[j]) * filterUV;
		shadowed += g_CascadeShadowMap.SampleCmpLevelZero(g_ShadowCompare, float3(tap, cascade), reference);
	}
	return 1.0 - shadowed / 32.0;
}

uint SelectCascade(float viewDepth)
{
	uint cascade = 0;
	[unroll]
	for (uint i = 0; i < 3; ++i)
	{
		if (viewDepth >= g_View.CascadeSplits[i])
			cascade = i + 1;
	}
	return cascade;
}

float DirectionalShadow(ShadingSurface s, LightData light, float3 L, float2x2 rotation)
{
	const float d = s.ViewDepth;
	if (d >= g_View.ShadowDistance)
		return 1.0;

	const uint cascade = SelectCascade(d);
	float lit = SampleCascade(s, light, L, cascade, rotation);

	// Blend into the next cascade over the last part of this one.
	const float cascadeStart = cascade == 0 ? g_View.NearClip : g_View.CascadeSplits[cascade - 1];
	const float cascadeEnd = g_View.CascadeSplits[cascade];
	const float blendStart = cascadeEnd - (cascadeEnd - cascadeStart) * g_View.CascadeBlendFraction;
	if (cascade < 3 && d > blendStart)
	{
		const float next = SampleCascade(s, light, L, cascade + 1, rotation);
		lit = lerp(lit, next, saturate((d - blendStart) / max(cascadeEnd - blendStart, 1e-5)));
	}

	// Fade to lit over the last 10% of the shadow distance.
	const float fadeStart = g_View.ShadowDistance * 0.9;
	return lerp(lit, 1.0, saturate((d - fadeStart) / max(g_View.ShadowDistance - fadeStart, 1e-5)));
}

// --- Spot: a tile of the atlas ---------------------------------------------------------------------

float SpotShadow(ShadingSurface s, LightData light, float3 L, ShadowData shadow, float2x2 rotation)
{
	const float axisDistance = max(dot(s.Position - light.Position, light.Direction), shadow.NearPlane);
	const float texelWorld = shadow.TexelSizeAtUnitDepth * axisDistance;
	const float scale = texelWorld / ShadowReferenceTexelSize;
	const ShadowBiasTerms terms = ComputeShadowBiasTerms(s.GeometricNormal, L);
	const float3 position = ApplyNormalOffset(s.Position, s.GeometricNormal, L, light.ShadowNormalBias * scale * terms.SinTheta);

	const float4 clip = mul(shadow.ViewProjection, float4(position, 1.0));
	if (clip.w <= shadow.NearPlane * 0.5)
		return 1.0;
	const float2 ndc = clip.xy / clip.w;
	const float2 tileUV = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
	if (any(tileUV < 0.0) || any(tileUV > 1.0))
		return 1.0;

	const float zReceiver = clip.w; // view depth along the light's axis
	const float nearPlane = shadow.NearPlane;
	const float farPlane = shadow.FarPlane;
	const float resolution = g_View.ShadowMapParams.z;
	const float texelUV = 1.0 / resolution;
	const float tanHalfFov = shadow.TexelSizeAtUnitDepth * resolution * 0.5;
	const float lightSizeUV = LocalLightRadius * light.ShadowSoftness / (2.0 * nearPlane * tanHalfFov);
	const float worldPerUV = 2.0 * zReceiver * tanHalfFov;
	const float baseBias = light.ShadowBias * scale;
	const float maxFilterUV = g_View.MaxShadowFilterTexels * texelUV;

	float filterUV = 1.5 * texelUV;
	if (light.ShadowSoftness > 0.0)
	{
		const float searchUV = clamp(lightSizeUV * (zReceiver - nearPlane) / zReceiver, texelUV, maxFilterUV);
		const float searchReference = PerspectiveShadowDepth(zReceiver - baseBias - searchUV * worldPerUV * terms.TanTheta, nearPlane, farPlane);
		float blockerSum = 0.0;
		float blockerCount = 0.0;
		[unroll]
		for (uint i = 0; i < 16; ++i)
		{
			const float2 tap = clamp(tileUV + mul(rotation, PoissonDisk16[i]) * searchUV, texelUV, 1.0 - texelUV);
			const float depth = g_SpotShadowAtlas.SampleLevel(g_PointClamp, tap * shadow.AtlasScaleOffset.xy + shadow.AtlasScaleOffset.zw, 0.0);
			if (depth > searchReference)
			{
				blockerSum += LinearizePerspectiveShadowDepth(depth, nearPlane, farPlane);
				blockerCount += 1.0;
			}
		}
		if (blockerCount == 0.0)
			return 1.0;
		const float zBlocker = blockerSum / blockerCount;
		const float penumbra = max(zReceiver - zBlocker, 0.0) / max(zBlocker, 1e-4);
		filterUV = clamp(penumbra * lightSizeUV * nearPlane / zReceiver, texelUV, maxFilterUV);
	}

	const float reference = PerspectiveShadowDepth(zReceiver - baseBias - filterUV * worldPerUV * terms.TanTheta, nearPlane, farPlane);
	const float inset = filterUV + texelUV;
	float shadowed = 0.0;
	[unroll]
	for (uint j = 0; j < 32; ++j)
	{
		const float2 tap = clamp(tileUV + mul(rotation, PoissonDisk32[j]) * filterUV, inset, 1.0 - inset);
		shadowed += g_SpotShadowAtlas.SampleCmpLevelZero(g_ShadowCompare, tap * shadow.AtlasScaleOffset.xy + shadow.AtlasScaleOffset.zw, reference);
	}
	return 1.0 - shadowed / 32.0;
}

// --- Point: a cube of the cube array ---------------------------------------------------------------

float PointShadow(ShadingSurface s, LightData light, float3 L, ShadowData shadow, float2x2 rotation)
{
	const float3 toReceiver = s.Position - light.Position;
	const float majorDistance = max(max(abs(toReceiver.x), abs(toReceiver.y)), abs(toReceiver.z));
	const float texelWorld = shadow.TexelSizeAtUnitDepth * max(majorDistance, shadow.NearPlane);
	const float scale = texelWorld / ShadowReferenceTexelSize;
	const ShadowBiasTerms terms = ComputeShadowBiasTerms(s.GeometricNormal, L);
	const float3 position = ApplyNormalOffset(s.Position, s.GeometricNormal, L, light.ShadowNormalBias * scale * terms.SinTheta);

	const float3 direction = position - light.Position;
	const float zReceiver = max(max(abs(direction.x), abs(direction.y)), abs(direction.z));
	if (zReceiver <= shadow.NearPlane)
		return 1.0;
	const float3 unitDirection = direction / zReceiver; // major component +-1: a point on the face plane

	// A tangent frame of the lookup direction for the Poisson offsets.
	const float3 axis = normalize(direction);
	const float3 helper = abs(axis.y) < 0.99 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
	const float3 tangent = normalize(cross(helper, axis));
	const float3 bitangent = cross(axis, tangent);

	const float nearPlane = shadow.NearPlane;
	const float farPlane = shadow.FarPlane;
	const float resolution = g_View.ShadowMapParams.w;
	const float texelUV = 1.0 / resolution; // face UV (0..1 across a face)
	const float lightSizeUV = LocalLightRadius * light.ShadowSoftness / (2.0 * nearPlane);
	const float worldPerUV = 2.0 * zReceiver;
	const float baseBias = light.ShadowBias * scale;
	const float maxFilterUV = g_View.MaxShadowFilterTexels * texelUV;
	const float cube = (float)shadow.Layer;

	float filterUV = 1.5 * texelUV;
	if (light.ShadowSoftness > 0.0)
	{
		const float searchUV = clamp(lightSizeUV * (zReceiver - nearPlane) / zReceiver, texelUV, maxFilterUV);
		const float searchReference = PerspectiveShadowDepth(zReceiver - baseBias - searchUV * worldPerUV * terms.TanTheta, nearPlane, farPlane);
		float blockerSum = 0.0;
		float blockerCount = 0.0;
		[unroll]
		for (uint i = 0; i < 16; ++i)
		{
			const float2 offset = mul(rotation, PoissonDisk16[i]) * (2.0 * searchUV);
			const float3 tap = unitDirection + tangent * offset.x + bitangent * offset.y;
			const float depth = g_PointShadowCubes.SampleLevel(g_PointClamp, float4(tap, cube), 0.0);
			if (depth > searchReference)
			{
				blockerSum += LinearizePerspectiveShadowDepth(depth, nearPlane, farPlane);
				blockerCount += 1.0;
			}
		}
		if (blockerCount == 0.0)
			return 1.0;
		const float zBlocker = blockerSum / blockerCount;
		const float penumbra = max(zReceiver - zBlocker, 0.0) / max(zBlocker, 1e-4);
		filterUV = clamp(penumbra * lightSizeUV * nearPlane / zReceiver, texelUV, maxFilterUV);
	}

	const float reference = PerspectiveShadowDepth(zReceiver - baseBias - filterUV * worldPerUV * terms.TanTheta, nearPlane, farPlane);
	float shadowed = 0.0;
	[unroll]
	for (uint j = 0; j < 32; ++j)
	{
		const float2 offset = mul(rotation, PoissonDisk32[j]) * (2.0 * filterUV);
		const float3 tap = unitDirection + tangent * offset.x + bitangent * offset.y;
		shadowed += g_PointShadowCubes.SampleCmpLevelZero(g_ShadowCompare, float4(tap, cube), reference);
	}
	return 1.0 - shadowed / 32.0;
}

#endif
