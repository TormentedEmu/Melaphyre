// Ground-truth ambient occlusion (Jimenez et al. 2016), structured after Intel's XeGTAO (MIT):
// Docs/Design/SceneRenderer.md §13, pass 2. GTAO's view frame is x right, y up, z forward; the
// prepass stores view-space normals of the engine's frame (z backwards), so z is negated.

#include "Common.hlsli"
#include "Noise.hlsli"
#include "Octahedral.hlsli"
#include "ShaderInterop/PassConstants.h"

Texture2D<float> g_ViewDepth : register(t0, space0);   // 5 mips
Texture2D<float2> g_Normals : register(t1, space0);    // full resolution, octahedral
SamplerState g_PointClamp : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<GTAOConstants> g_GTAO;

float3 ViewPosition(float2 uv, float viewDepth)
{
	if ((g_GTAO.Flags & AOFlagOrthographic) != 0)
		return float3(g_GTAO.NDCToViewMul * uv + g_GTAO.NDCToViewAdd, viewDepth);
	return float3((g_GTAO.NDCToViewMul * uv + g_GTAO.NDCToViewAdd) * viewDepth, viewDepth);
}

float MainPS(float4 position : SV_Position) : SV_Target0
{
	const float2 pixel = floor(position.xy);
	const float2 uv = (pixel + 0.5) * g_GTAO.ViewportPixelSize;
	const float viewDepth = g_ViewDepth.SampleLevel(g_PointClamp, uv, 0.0);
	// The sky (or anything at an enormous distance) is unoccluded.
	if (viewDepth > 1e5)
		return 1.0;

	const float3 engineNormal = DecodeOctahedral(g_Normals.SampleLevel(g_PointClamp, uv, 0.0));
	const float3 normal = normalize(float3(engineNormal.xy, -engineNormal.z));
	const float3 center = ViewPosition(uv, viewDepth);
	const float3 viewVector = (g_GTAO.Flags & AOFlagOrthographic) != 0 ? float3(0.0, 0.0, -1.0) : normalize(-center);

	const float effectRadius = g_GTAO.EffectRadius * g_GTAO.RadiusMultiplier;
	const float falloffRange = g_GTAO.EffectFalloffRange * effectRadius;
	const float falloffFrom = effectRadius * (1.0 - g_GTAO.EffectFalloffRange);
	const float falloffMul = -1.0 / max(falloffRange, 1e-6);
	const float falloffAdd = falloffFrom / max(falloffRange, 1e-6) + 1.0;

	// The radius in pixels at this depth.
	const float2 pixelSizeAtDepth = (g_GTAO.Flags & AOFlagOrthographic) != 0 ? abs(g_GTAO.NDCToViewMul) * g_GTAO.ViewportPixelSize : abs(g_GTAO.NDCToViewMul) * g_GTAO.ViewportPixelSize * viewDepth;
	const float screenRadius = effectRadius / max(pixelSizeAtDepth.x, 1e-8);
	// Tiny radii cannot be sampled meaningfully: fade the effect out.
	float visibility = saturate((10.0 - screenRadius) / 100.0) * 0.5;
	const float minS = 1.3 / max(screenRadius, 1e-4);

	const float noiseSlice = InterleavedGradientNoise(pixel);
	const float noiseSample = InterleavedGradientNoise(pixel + float2(5.588238, 5.588238));
	const uint sliceCount = max(g_GTAO.SliceCount, 1u);
	const uint stepCount = max(g_GTAO.StepsPerSlice, 1u);

	for (uint slice = 0; slice < sliceCount; ++slice)
	{
		const float phi = (slice + noiseSlice) / sliceCount * MP_PI;
		float sinPhi, cosPhi;
		sincos(phi, sinPhi, cosPhi);
		// Screen space has y down, view space y up.
		const float2 omega = float2(cosPhi, -sinPhi) * screenRadius;
		const float3 direction = float3(cosPhi, sinPhi, 0.0);
		const float3 orthoDirection = direction - dot(direction, viewVector) * viewVector;
		const float3 axis = normalize(cross(orthoDirection, viewVector) + 1e-12);
		const float3 projectedNormal = normal - axis * dot(normal, axis);
		float projectedNormalLength = length(projectedNormal);
		const float signNormal = sign(dot(orthoDirection, projectedNormal));
		const float cosNormal = saturate(dot(projectedNormal, viewVector) / max(projectedNormalLength, 1e-6));
		const float n = signNormal * acos(cosNormal);

		const float lowHorizonCos0 = cos(n + MP_PI * 0.5);
		const float lowHorizonCos1 = cos(n - MP_PI * 0.5);
		float horizonCos0 = lowHorizonCos0;
		float horizonCos1 = lowHorizonCos1;

		for (uint step = 0; step < stepCount; ++step)
		{
			const float stepNoise = frac(noiseSample + (slice + step * stepCount) * 0.6180339887498948);
			float s = (step + stepNoise) / stepCount;
			s = pow(s, g_GTAO.SampleDistributionPower) + minS;
			float2 sampleOffset = s * omega;
			const float mip = clamp(log2(length(sampleOffset)) - g_GTAO.DepthMipSamplingOffset, 0.0, 4.0);
			sampleOffset = round(sampleOffset) * g_GTAO.ViewportPixelSize;

			const float2 uv0 = uv + sampleOffset;
			const float2 uv1 = uv - sampleOffset;
			const float3 delta0 = ViewPosition(uv0, g_ViewDepth.SampleLevel(g_PointClamp, uv0, mip)) - center;
			const float3 delta1 = ViewPosition(uv1, g_ViewDepth.SampleLevel(g_PointClamp, uv1, mip)) - center;
			const float distance0 = length(delta0);
			const float distance1 = length(delta1);
			const float weight0 = saturate(distance0 * falloffMul + falloffAdd);
			const float weight1 = saturate(distance1 * falloffMul + falloffAdd);
			const float shc0 = lerp(lowHorizonCos0, dot(delta0 / max(distance0, 1e-6), viewVector), weight0);
			const float shc1 = lerp(lowHorizonCos1, dot(delta1 / max(distance1, 1e-6), viewVector), weight1);
			horizonCos0 = max(horizonCos0, shc0);
			horizonCos1 = max(horizonCos1, shc1);
		}

		projectedNormalLength = lerp(projectedNormalLength, 1.0, 0.05);
		float h0 = -acos(clamp(horizonCos1, -1.0, 1.0));
		float h1 = acos(clamp(horizonCos0, -1.0, 1.0));
		h0 = n + clamp(h0 - n, -MP_PI * 0.5, MP_PI * 0.5);
		h1 = n + clamp(h1 - n, -MP_PI * 0.5, MP_PI * 0.5);
		const float sinN = sin(n);
		const float arc0 = (cosNormal + 2.0 * h0 * sinN - cos(2.0 * h0 - n)) * 0.25;
		const float arc1 = (cosNormal + 2.0 * h1 * sinN - cos(2.0 * h1 - n)) * 0.25;
		visibility += projectedNormalLength * (arc0 + arc1);
	}

	visibility /= sliceCount;
	visibility = pow(saturate(visibility), g_GTAO.FinalValuePower);
	return max(0.03, visibility);
}
