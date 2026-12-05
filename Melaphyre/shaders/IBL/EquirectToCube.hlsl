// Equirectangular environment -> cube face (Docs/Design/SceneRenderer.md §14.1 step 2). The image
// centre maps to -Z (what a default camera sees) and +X lies to the right.

#include "Common.hlsli"
#include "CubeMap.hlsli"
#include "ShaderInterop/PassConstants.h"

Texture2D<float4> g_Equirect : register(t0, space0);
SamplerState g_EquirectSampler : register(s0, space0); // linear, wrap U, clamp V
[[vk::push_constant]] ConstantBuffer<IBLConstants> g_IBL;

float4 MainPS(float4 position : SV_Position) : SV_Target0
{
	const float s = 2.0 * position.x / g_IBL.FaceSize - 1.0;
	const float t = 2.0 * position.y / g_IBL.FaceSize - 1.0;
	const float3 d = normalize(CubeFaceDirection(g_IBL.Face, s, t));
	const float2 uv = float2(0.5 + atan2(d.x, -d.z) / (2.0 * MP_PI), acos(clamp(d.y, -1.0, 1.0)) / MP_PI);
	const float3 color = g_Equirect.SampleLevel(g_EquirectSampler, uv, 0.0).rgb;
	return float4(clamp(color, 0.0, 65504.0), 1.0);
}
