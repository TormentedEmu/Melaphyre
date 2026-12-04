// A fullscreen triangle that samples a texture (texel-exact with a nearest sampler at equal sizes).

#include "Common.hlsli"

Texture2D<float4> g_Texture : register(t0, space0);
SamplerState g_Sampler : register(s0, space0);

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
};

VSOutput MainVS(uint vertexID : SV_VertexID)
{
	const FullscreenVertex vertex = MakeFullscreenTriangle(vertexID);
	VSOutput output;
	output.Position = vertex.Position;
	output.UV = vertex.UV;
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	return g_Texture.Sample(g_Sampler, input.UV);
}
