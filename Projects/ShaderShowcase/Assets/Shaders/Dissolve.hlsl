// Dissolve: the surface burns away along procedural noise, with a glowing edge. Use it with AlphaMode
// Mask: the alpha is the distance above the burn front, so the cutoff test (and the shadow and depth
// passes, which run the same function) removes what has burnt.
#pragma property float Progress = 0.4 range(0, 1)
#pragma property float Speed = 0.15 range(0, 2)
#pragma property float NoiseScale = 3 range(0.1, 20)
#pragma property color EdgeColor = (1, 0.45, 0.1, 1)
#pragma property float EdgeWidth = 0.06 range(0, 0.5)
#pragma property float EdgeGlow = 6 range(0, 50)

float DissolveHash(float3 p)
{
	p = frac(p * 0.3183099 + 0.1);
	p *= 17.0;
	return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

// Value noise in [0, 1].
float DissolveNoise(float3 x)
{
	const float3 i = floor(x);
	const float3 f = frac(x);
	const float3 u = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(lerp(DissolveHash(i + float3(0, 0, 0)), DissolveHash(i + float3(1, 0, 0)), u.x),
					lerp(DissolveHash(i + float3(0, 1, 0)), DissolveHash(i + float3(1, 1, 0)), u.x), u.y),
				lerp(lerp(DissolveHash(i + float3(0, 0, 1)), DissolveHash(i + float3(1, 0, 1)), u.x),
					lerp(DissolveHash(i + float3(0, 1, 1)), DissolveHash(i + float3(1, 1, 1)), u.x), u.y), u.z);
}

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	// Noise in object space follows the object; the front sweeps back and forth over time.
	const float3 p = (input.WorldPosition - input.ObjectOrigin) * NoiseScale;
	const float noise = DissolveNoise(p) * 0.65 + DissolveNoise(p * 2.13) * 0.35;
	const float front = saturate(Progress + 0.35 * sin(input.Time * Speed * 6.2831853));
	const float above = noise - front;
	output.Alpha = above;
	output.Emission += EdgeColor.rgb * EdgeGlow * (1.0 - smoothstep(0.0, EdgeWidth, above));
}
