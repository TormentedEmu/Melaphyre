#ifndef MP_OCTAHEDRAL_HLSLI
#define MP_OCTAHEDRAL_HLSLI

// Octahedral unit-vector encoding (Cigolle et al. 2014) into [-1, 1]^2.

float2 OctahedralWrap(float2 v)
{
	return (1.0 - abs(v.yx)) * select(v >= 0.0, float2(1.0, 1.0), float2(-1.0, -1.0));
}

float2 EncodeOctahedral(float3 n)
{
	n /= max(abs(n.x) + abs(n.y) + abs(n.z), 1e-8);
	return n.z >= 0.0 ? n.xy : OctahedralWrap(n.xy);
}

float3 DecodeOctahedral(float2 f)
{
	float3 n = float3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
	const float t = saturate(-n.z);
	n.xy += select(n.xy >= 0.0, float2(-t, -t), float2(t, t));
	return normalize(n);
}

#endif
