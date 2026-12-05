// Debug lines (Docs/Design/SceneRenderer.md §16.2): each segment is a screen-aligned quad of
// Width + 2 * AntiAlias pixels (6 vertices per instance), clipped against the near plane, with an
// analytic anti-aliased edge. Colours are sRGB: the overlay blends in display space.

#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/ViewConstants.h"

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
StructuredBuffer<LineSegment> g_Lines : register(t0, space1);
[[vk::push_constant]] ConstantBuffer<LineDrawConstants> g_Line;

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float4 Color : COLOR0;
	[[vk::location(1)]] float Edge : TEXCOORD0;
	[[vk::location(2)]] float HalfWidth : TEXCOORD1;
};

float4 UnpackColor(uint color)
{
	return float4(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF, color >> 24) / 255.0;
}

VSOutput MainVS(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	static const float2 corners[6] = { float2(0, -1), float2(1, -1), float2(1, 1), float2(0, -1), float2(1, 1), float2(0, 1) };
	const LineSegment segment = g_Lines[g_Line.FirstSegment + instanceID];
	float4 a = mul(g_View.ViewProjection, float4(segment.Start, 1.0));
	float4 b = mul(g_View.ViewProjection, float4(segment.End, 1.0));

	VSOutput output;
	output.Color = UnpackColor(segment.Color);
	output.HalfWidth = max(segment.Width, 0.5) * 0.5 + g_Line.AntiAlias;
	output.Edge = 0.0;

	// Clip against the near plane (perspective: w = view depth).
	if ((g_View.ViewFlags & ViewFlagOrthographic) == 0)
	{
		const float nearW = g_View.NearClip;
		if (a.w < nearW && b.w < nearW)
		{
			output.Position = float4(0.0, 0.0, -1.0, 1.0); // behind the camera: culled
			return output;
		}
		if (a.w < nearW)
			a = lerp(a, b, (nearW - a.w) / (b.w - a.w));
		else if (b.w < nearW)
			b = lerp(b, a, (nearW - b.w) / (a.w - b.w));
	}

	const float2 halfViewport = g_View.ViewportSize * 0.5;
	const float2 screenA = a.xy / a.w * halfViewport;
	const float2 screenB = b.xy / b.w * halfViewport;
	float2 direction = screenB - screenA;
	const float length2 = dot(direction, direction);
	direction = length2 > 1e-8 ? direction * rsqrt(length2) : float2(1.0, 0.0);
	const float2 normal = float2(-direction.y, direction.x);

	const float2 corner = corners[vertexID];
	float4 position = corner.x > 0.5 ? b : a;
	const float2 offsetPixels = normal * corner.y * output.HalfWidth + direction * (corner.x > 0.5 ? 1.0 : -1.0) * g_Line.AntiAlias;
	position.xy += offsetPixels / halfViewport * position.w;
	// A little towards the camera, so lines lying on surfaces win the depth test.
	position.z *= 1.0 + 1e-4;
	output.Position = position;
	output.Edge = corner.y * output.HalfWidth;
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	const float coverage = saturate((input.HalfWidth - abs(input.Edge)) / max(g_Line.AntiAlias, 1e-3));
	return float4(input.Color.rgb, input.Color.a * coverage);
}
