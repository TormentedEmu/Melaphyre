// Editor icons (Docs/Design/SceneRenderer.md §16.5): screen-facing billboards of Size pixels at an
// entity's position, drawn as procedural signed-distance shapes (light, camera, audio source) with a
// dark outline. MP_WRITE_PICK_ID=1 writes the entity's pick ID instead (discarding below half
// coverage), so entities without meshes can be clicked.

#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/ViewConstants.h"

#ifndef MP_WRITE_PICK_ID
	#define MP_WRITE_PICK_ID 0
#endif

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
[[vk::push_constant]] ConstantBuffer<IconDrawConstants> g_Icon;

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Local : TEXCOORD0; // [-1, 1], y up
};

VSOutput MainVS(uint vertexID : SV_VertexID)
{
	static const float2 corners[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
	const float2 corner = corners[vertexID];
	float4 clip = mul(g_View.ViewProjection, float4(g_Icon.Position, 1.0));
	VSOutput output;
	output.Local = corner;
	if (clip.w <= 1e-4)
	{
		output.Position = float4(0.0, 0.0, -1.0, 1.0); // behind the camera
		return output;
	}
	clip.xy += corner * g_Icon.Size * g_View.InvViewportSize * clip.w;
	// Icons are drawn without depth testing; keep z inside the clip volume.
	clip.z = clip.w * 0.5;
	output.Position = clip;
	return output;
}

float Box(float2 p, float2 center, float2 halfSize)
{
	const float2 d = abs(p - center) - halfSize;
	return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}

float Circle(float2 p, float2 center, float radius)
{
	return length(p - center) - radius;
}

float Segment(float2 p, float2 a, float2 b, float radius)
{
	const float2 pa = p - a;
	const float2 ba = b - a;
	const float h = saturate(dot(pa, ba) / dot(ba, ba));
	return length(pa - ba * h) - radius;
}

// The signed distance of the icon shape (negative inside), in local units.
float IconDistance(float2 p)
{
	if (g_Icon.Icon == IconLight)
	{
		float d = Circle(p, float2(0.0, 0.0), 0.38);
		[unroll]
		for (int i = 0; i < 8; ++i)
		{
			const float angle = i * 0.785398163;
			const float2 direction = float2(cos(angle), sin(angle));
			d = min(d, Segment(p, direction * 0.56, direction * 0.84, 0.07));
		}
		return d;
	}
	if (g_Icon.Icon == IconCamera)
	{
		const float body = Box(p, float2(-0.2, 0.0), float2(0.5, 0.36));
		// The lens: a trapezoid opening to the right.
		const float lens = max(max(-(p.x - 0.32), p.x - 0.86), abs(p.y) - (0.12 + (p.x - 0.32) * 0.5));
		return min(body, lens);
	}
	if (g_Icon.Icon == IconParticles)
	{
		// A burst: a dot and three sparks flying out of it.
		float d = Circle(p, float2(-0.28, -0.28), 0.26);
		d = min(d, Circle(p, float2(0.5, 0.0), 0.16));
		d = min(d, Circle(p, float2(0.0, 0.5), 0.16));
		d = min(d, Circle(p, float2(0.42, 0.42), 0.13));
		return min(d, Segment(p, float2(-0.28, -0.28), float2(0.62, 0.62), 0.05));
	}
	// Audio: a speaker and two sound waves.
	const float box = Box(p, float2(-0.62, 0.0), float2(0.16, 0.22));
	const float cone = max(max(-(p.x + 0.46), p.x + 0.06), abs(p.y) - (0.22 + (p.x + 0.46) * 0.9));
	const float radius = length(p - float2(-0.06, 0.0));
	const float waves = max(min(abs(radius - 0.42), abs(radius - 0.72)) - 0.06, -(p.x - 0.1) + abs(p.y) * 0.35);
	return min(min(box, cone), max(waves, abs(p.y) - 0.62));
}

#if MP_WRITE_PICK_ID
uint MainPS(VSOutput input) : SV_Target0
{
	if (IconDistance(input.Local) > 0.08)
		discard;
	return g_Icon.PickID;
}
#else
float4 MainPS(VSOutput input) : SV_Target0
{
	const float d = IconDistance(input.Local);
	const float aa = max(fwidth(d), 1e-4);
	const float fill = 1.0 - smoothstep(-aa, aa, d);
	const float outline = 1.0 - smoothstep(-aa, aa, d - 0.12);
	const float alpha = max(fill, outline * 0.85) * g_Icon.Color.a;
	if (alpha <= 0.002)
		discard;
	const float3 color = lerp(float3(0.06, 0.06, 0.06), g_Icon.Color.rgb, fill);
	return float4(color, alpha);
}
#endif
