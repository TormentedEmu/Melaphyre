// The editor's ground grid (Docs/Design/SceneRenderer.md §16.3): a camera-centred quad on y = 0 with
// derivative anti-aliased 1 m and 10 m lines, the X axis red, the Z axis blue, fading with distance.
// Depth is nudged towards the camera so the grid wins over geometry lying exactly on y = 0.

#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/ViewConstants.h"

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
[[vk::push_constant]] ConstantBuffer<GridConstants> g_Grid;

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float3 WorldPosition : POSITION;
};

VSOutput MainVS(uint vertexID : SV_VertexID)
{
	static const float2 corners[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
	const float2 corner = corners[vertexID];
	VSOutput output;
	output.WorldPosition = float3(g_Grid.Plane.x + corner.x * g_Grid.Plane.z, 0.0, g_Grid.Plane.y + corner.y * g_Grid.Plane.z);
	output.Position = mul(g_View.ViewProjection, float4(output.WorldPosition, 1.0));
	return output;
}

// Coverage of grid lines with cells of `cell` metres, `width` pixels wide.
float GridLines(float2 coordinate, float cell, float width)
{
	const float2 scaled = coordinate / cell;
	const float2 derivative = max(fwidth(scaled), 1e-6);
	const float2 distance = abs(frac(scaled - 0.5) - 0.5) / derivative;
	return 1.0 - saturate(min(distance.x, distance.y) - (width * 0.5 - 0.5));
}

struct PSOutput
{
	float4 Color : SV_Target0;
	float Depth : SV_Depth;
};

PSOutput MainPS(VSOutput input)
{
	const float2 coordinate = input.WorldPosition.xz;
	const float2 minorDerivative = fwidth(coordinate / g_Grid.MinorCell);
	// The minor grid fades out where its cells shrink below a few pixels.
	const float minorFade = saturate(1.0 - (max(minorDerivative.x, minorDerivative.y) - 0.1) / 0.15);
	const float minor = GridLines(coordinate, g_Grid.MinorCell, g_Grid.LineWidth) * minorFade;
	const float major = GridLines(coordinate, g_Grid.MajorCell, g_Grid.LineWidth * 1.5);

	float3 color = float3(0.55, 0.55, 0.55);
	float alpha = max(minor * 0.35, major * 0.6);
	// Axes: X (z = 0) red, Z (x = 0) blue.
	const float2 axisDerivative = max(fwidth(coordinate), 1e-6);
	const float xAxis = 1.0 - saturate(abs(coordinate.y) / axisDerivative.y - (g_Grid.LineWidth - 0.5));
	const float zAxis = 1.0 - saturate(abs(coordinate.x) / axisDerivative.x - (g_Grid.LineWidth - 0.5));
	if (xAxis > 0.0)
	{
		color = lerp(color, float3(0.9, 0.25, 0.25), xAxis);
		alpha = max(alpha, xAxis * 0.9);
	}
	if (zAxis > 0.0)
	{
		color = lerp(color, float3(0.25, 0.45, 0.95), zAxis);
		alpha = max(alpha, zAxis * 0.9);
	}

	const float distance = length(input.WorldPosition - g_View.CameraPosition);
	alpha *= saturate(1.0 - distance / g_Grid.Plane.w) * g_Grid.Opacity;
	if (alpha <= 0.002)
		discard;

	PSOutput output;
	output.Color = float4(color, alpha);
	output.Depth = saturate(input.Position.z * (1.0 + 1e-5));
	return output;
}
