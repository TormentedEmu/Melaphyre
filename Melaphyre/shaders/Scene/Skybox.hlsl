// Skybox (Docs/Design/SceneRenderer.md §14.3): a full-screen triangle at depth 0 (the reversed-Z far
// plane) tested GreaterEqual, so it only covers pixels nothing was drawn on. SkyboxBlur > 0 samples
// the GGX-prefiltered cube instead of the radiance cube.

#define MP_BIND_FRAME
#define MP_BIND_VIEW
#define MP_BIND_LIGHTING
#include "SceneBindings.hlsli"
#include "CubeMap.hlsli"
#include "Fog.hlsli"

// The sky is behind all the fog of the scene.
static const float SkyDistance = 100000.0;

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 NDC : TEXCOORD0;
};

VSOutput MainVS(uint vertexID : SV_VertexID)
{
	const float2 uv = float2((vertexID << 1) & 2, vertexID & 2);
	VSOutput output;
	output.NDC = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
	output.Position = float4(output.NDC, 0.0, 1.0);
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	// Two points on the pixel's ray (finite depths, valid for perspective, infinite and orthographic).
	const float4 nearPoint = mul(g_View.InverseViewProjection, float4(input.NDC, 1.0, 1.0));
	const float4 farPoint = mul(g_View.InverseViewProjection, float4(input.NDC, 0.5, 1.0));
	const float3 direction = normalize(farPoint.xyz / farPoint.w - nearPoint.xyz / nearPoint.w + 1e-12);
	const float3 environmentDirection = RotateAboutY(direction, -g_View.EnvironmentRotation);

	float3 color;
	if (g_View.SkyboxBlur > 0.0)
		color = g_PrefilteredEnvironment.SampleLevel(g_LinearClamp, environmentDirection, g_View.SkyboxBlur * (g_View.PrefilteredMipCount - 1.0)).rgb;
	else
		color = g_RadianceEnvironment.SampleLevel(g_LinearClamp, environmentDirection, 0.0).rgb;
	color *= g_View.EnvironmentIntensity;
	color = lerp(color, g_View.FogColor, g_View.FogSkyOpacity * FogOpacityAlong(g_View.CameraPosition, direction, SkyDistance));
	return float4(min(color, 65504.0), 1.0);
}
