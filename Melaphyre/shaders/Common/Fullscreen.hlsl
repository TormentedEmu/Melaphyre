// The vertex shader of every full-screen pass: one triangle that covers the viewport, no vertex
// buffer. UV (0, 0) is the top-left of the framebuffer.

#include "Common.hlsli"

struct FullscreenOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
};

FullscreenOutput MainVS(uint vertexID : SV_VertexID)
{
	const FullscreenVertex vertex = MakeFullscreenTriangle(vertexID);
	FullscreenOutput output;
	output.Position = vertex.Position;
	output.UV = vertex.UV;
	return output;
}
