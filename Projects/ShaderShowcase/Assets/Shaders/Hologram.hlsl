// Hologram: scan lines that scroll up the object, a fresnel glow and a flicker. Use it with ShadingModel
// Unlit and AlphaMode Blend.
#pragma property color GlowColor = (0.2, 0.9, 1, 1)
#pragma property float LineDensity = 40 range(1, 200)
#pragma property float ScrollSpeed = 0.6 range(-5, 5)
#pragma property float Fresnel = 2.5 range(0.5, 8)
#pragma property float Opacity = 0.55 range(0, 1)

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	const float height = input.WorldPosition.y - input.ObjectOrigin.y;
	const float lines = 0.5 + 0.5 * sin((height - input.Time * ScrollSpeed) * LineDensity);
	const float rim = pow(1.0 - saturate(abs(dot(input.Normal, input.ViewDirection))), Fresnel);
	const float flicker = 0.85 + 0.15 * sin(input.Time * 23.0) * sin(input.Time * 7.0);
	output.Albedo = float3(0.0, 0.0, 0.0);
	output.Emission = GlowColor.rgb * (0.35 + 0.65 * lines + 1.5 * rim) * flicker;
	output.Alpha = saturate(Opacity * (0.4 + 0.6 * lines) + rim);
}
