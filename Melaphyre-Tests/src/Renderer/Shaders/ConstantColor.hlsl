// A fullscreen triangle filled with the color of a (volatile) constant buffer.

#include "Common.hlsli"

struct ColorConstants
{
	float4 Color;
};

ConstantBuffer<ColorConstants> g_Constants : register(b0, space0);

struct VSOutput
{
	float4 Position : SV_Position;
};

VSOutput MainVS(uint vertexID : SV_VertexID)
{
	VSOutput output;
	output.Position = MakeFullscreenTriangle(vertexID).Position;
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	return g_Constants.Color;
}
