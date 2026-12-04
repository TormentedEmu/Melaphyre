// A fullscreen triangle whose color comes from permutation defines: red = MP_TEST_RED (0 or 1),
// green = MP_TEST_GREEN / 255.

#include "Common.hlsli"

#ifndef MP_TEST_RED
	#define MP_TEST_RED 0
#endif
#ifndef MP_TEST_GREEN
	#define MP_TEST_GREEN 0
#endif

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
	return float4(float(MP_TEST_RED), float(MP_TEST_GREEN) / 255.0, 0.0, 1.0);
}
