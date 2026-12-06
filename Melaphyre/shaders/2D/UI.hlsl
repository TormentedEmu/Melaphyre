// UI quads (Docs/Design/UI.md §9): one instance per quad (6 vertices) of a canvas in paint order.
// Positions are element units mapped by the element's 2D affine into canvas pixels (y down), then to
// clip space by CanvasToClip: the screen (Game view, runtime) or the Scene view's camera. Colours are
// sRGB blended in display space like screen text. Pixels outside ClipRect (masks) are discarded.

#include "ShaderInterop/Renderer2D.h"

StructuredBuffer<UIQuadInstance> g_Quads : register(t0, space0);
Texture2D<float4> g_Texture : register(t1, space0);
SamplerState g_Sampler : register(s0, space0);
[[vk::push_constant]] ConstantBuffer<UIDrawConstants> g_Draw;

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
	[[vk::location(1)]] float4 Color : COLOR0;
	[[vk::location(2)]] float2 CanvasPosition : TEXCOORD1;
	[[vk::location(3)]] nointerpolation float4 ClipRect : TEXCOORD2;
	[[vk::location(4)]] float2 Local : TEXCOORD3;
	[[vk::location(5)]] nointerpolation uint Flags : TEXCOORD4;
	[[vk::location(6)]] nointerpolation float2 Fill : TEXCOORD5;
};

VSOutput MainVS(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	static const float2 corners[6] = { float2(0, 0), float2(1, 0), float2(1, 1), float2(0, 0), float2(1, 1), float2(0, 1) };
	const UIQuadInstance quad = g_Quads[g_Draw.FirstInstance + instanceID];
	const float2 corner = corners[vertexID];
	const float2 local = lerp(quad.Rect.xy, quad.Rect.zw, corner);
	const float2 canvas = quad.Transform.xy * local.x + quad.Transform.zw * local.y + quad.Translation;

	VSOutput output;
	output.Position = mul(g_Draw.CanvasToClip, float4(canvas, 0.0, 1.0));
	output.UV = lerp(quad.UVRect.xy, quad.UVRect.zw, corner);
	output.Color = float4(quad.Color & 0xFF, (quad.Color >> 8) & 0xFF, (quad.Color >> 16) & 0xFF, quad.Color >> 24) / 255.0;
	output.CanvasPosition = canvas;
	output.ClipRect = quad.ClipRect;
	output.Local = corner;
	output.Flags = quad.Flags;
	output.Fill = quad.Fill.xy;
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	if (any(input.CanvasPosition < input.ClipRect.xy) || any(input.CanvasPosition >= input.ClipRect.zw))
		discard;

	const float4 texel = g_Texture.Sample(g_Sampler, input.UV);
	// Derivatives before any branch: the flags are constant per quad, but keep them uniform anyway.
	const float distanceWidth = max(fwidth(texel.r), 1e-5) * 0.7;
	float4 color;
	if ((input.Flags & UIQuadFlagText) != 0)
	{
		const float edge = 128.0 / 255.0; // the atlas's glyph edge (Assets: onedge value 128)
		const float alpha = smoothstep(edge - distanceWidth, edge + distanceWidth, texel.r);
		color = float4(input.Color.rgb, input.Color.a * alpha);
	}
	else
	{
		color = texel * input.Color;
	}

	if ((input.Flags & UIQuadFlagRadialFill) != 0)
	{
		// The angle of this pixel from the start direction, in the fill's turning direction.
		const float2 offset = input.Local - 0.5;
		const float turn = 6.28318530718;
		float angle = atan2(offset.y, offset.x) - input.Fill.y;
		if ((input.Flags & UIQuadFlagClockwise) == 0)
			angle = -angle;
		angle = angle - turn * floor(angle / turn);
		if (angle > input.Fill.x * turn)
			discard;
	}

	if (color.a <= 0.0)
		discard;
	return color;
}
