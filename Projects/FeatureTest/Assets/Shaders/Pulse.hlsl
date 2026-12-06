// Pulse: a surface shader of the FeatureTest (Docs/Design/Materials.md). The emission pulses over time.
#pragma property color GlowColor = (0.2, 0.8, 1, 1)
#pragma property float Speed = 2 range(0, 20)
#pragma property float2 Scale = (1, 1)
#pragma property texture Mask = white

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	const float pulse = 0.5 + 0.5 * sin(input.Time * Speed);
	const float mask = Mask.Sample(MaskSampler, input.UV * Scale).r;
	output.Emission += GlowColor.rgb * pulse * mask;
}
