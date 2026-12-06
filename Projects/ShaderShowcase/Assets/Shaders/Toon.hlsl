// Toon: banded lighting from the main directional light, a rim and an outline-like dark edge. Use it with
// ShadingModel Unlit: the shader does the lighting itself.
#pragma property color Tint = (0.95, 0.55, 0.3, 1)
#pragma property float Bands = 3 range(1, 8)
#pragma property float Ambient = 0.25 range(0, 1)
#pragma property color RimColor = (1, 0.95, 0.8, 1)
#pragma property float RimPower = 3 range(0.5, 16)

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	float3 lightDirection;
	float3 lightColor;
	GetMainLight(lightDirection, lightColor);
	const float diffuse = saturate(dot(input.Normal, lightDirection));
	const float banded = floor(diffuse * Bands + 0.5) / Bands;
	const float3 albedo = output.Albedo * Tint.rgb;
	const float rim = pow(1.0 - saturate(dot(input.Normal, input.ViewDirection)), RimPower);
	const float edge = smoothstep(0.15, 0.3, saturate(dot(input.Normal, input.ViewDirection)));
	output.Albedo = albedo * (Ambient + banded * min(lightColor, 1.5)) * edge;
	output.Emission += RimColor.rgb * step(0.5, rim) * 0.6;
}
