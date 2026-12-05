// Copies a texture into a render target of another size or format: the runtime's present (Mode 0 to
// UNORM targets, Mode 4 to sRGB targets, which encode on write) and debug views of intermediate targets
// (1 scaled single channel, 2 single channel, 3 octahedral normals).

#include "ColorSpace.hlsli"
#include "Octahedral.hlsli"
#include "ShaderInterop/PassConstants.h"

Texture2D<float4> g_Source : register(t0, space0);
SamplerState g_LinearClamp : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<BlitConstants> g_Blit;

struct PSInput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
};

float4 MainPS(PSInput input) : SV_Target0
{
	const float4 value = g_Source.SampleLevel(g_LinearClamp, input.UV, 0.0);
	switch (g_Blit.Mode)
	{
		case 1: return float4(saturate(value.rrr * g_Blit.Scale + g_Blit.Bias), 1.0);
		case 2: return float4(saturate(value.rrr), 1.0);
		case 3: return float4(DecodeOctahedral(value.xy) * 0.5 + 0.5, 1.0);
		case 4: return float4(SrgbToLinear(value.rgb), 1.0);
		default: return float4(value.rgb, 1.0);
	}
}
