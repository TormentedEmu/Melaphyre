#ifndef MP_SAMPLING_HLSLI
#define MP_SAMPLING_HLSLI

#include "Common.hlsli"

// The i-th of `count` Hammersley points.
float2 Hammersley(uint i, uint count)
{
	return float2((i + 0.5) / count, reversebits(i) * 2.3283064365386963e-10);
}

// A GGX-distributed half vector in tangent space (z = normal).
float3 ImportanceSampleGGX(float2 xi, float alpha)
{
	const float phi = 2.0 * MP_PI * xi.x;
	const float a2 = alpha * alpha;
	const float cosTheta = sqrt((1.0 - xi.y) / (1.0 + (a2 - 1.0) * xi.y));
	const float sinTheta = sqrt(saturate(1.0 - cosTheta * cosTheta));
	return float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
}

float3 TangentToWorld(float3 v, float3 n)
{
	const float3 up = abs(n.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
	const float3 tangentX = normalize(cross(up, n));
	const float3 tangentY = cross(n, tangentX);
	return tangentX * v.x + tangentY * v.y + n * v.z;
}

#endif
