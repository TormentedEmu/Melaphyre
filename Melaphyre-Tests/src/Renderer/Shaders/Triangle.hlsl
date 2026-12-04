// One triangle from SV_VertexID (no vertex buffer), filled with a push-constant color.

#include "Common.hlsli"

struct TrianglePushConstants
{
	float4 Color;
};

[[vk::push_constant]] ConstantBuffer<TrianglePushConstants> g_Push;

struct VSOutput
{
	float4 Position : SV_Position;
};

// Top-left, top-right, middle-left in clip space (NDC +Y is the top): clockwise on screen.
static const float2 TrianglePositions[3] = { float2(-1.0, 1.0), float2(1.0, 1.0), float2(-1.0, 0.0) };

VSOutput MainVS(uint vertexID : SV_VertexID)
{
	VSOutput output;
	output.Position = float4(TrianglePositions[vertexID], 0.0, 1.0);
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	return g_Push.Color;
}
