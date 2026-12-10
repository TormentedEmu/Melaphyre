// Particles (Docs/Design/Particles.md §6): one instance per particle (6 vertices), unlit, drawn into the HDR
// target with the depth test on and depth writes off; straight alpha blended, or added (premultiplied here).

#include "ColorSpace.hlsli"
#include "ShaderInterop/Particles.h"
#include "ShaderInterop/ViewConstants.h"

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
StructuredBuffer<ParticleInstance> g_Instances : register(t0, space1);
Texture2D<float4> g_Texture : register(t1, space1);
SamplerState g_Sampler : register(s0, space1);
[[vk::push_constant]] ConstantBuffer<ParticleDrawConstants> g_Draw;

#include "Fog.hlsli"

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 UV : TEXCOORD0;
	[[vk::location(1)]] float4 Color : COLOR0;
	[[vk::location(2)]] float Fog : TEXCOORD1; // at the particle's corners: quads are small
};

float4 UnpackColor(uint packed)
{
	const float4 srgb = float4(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF, packed >> 24) / 255.0;
	return float4(SrgbToLinear(srgb.rgb), srgb.a);
}

float2 UnpackUV(uint packed)
{
	return float2(packed & 0xFFFF, packed >> 16) / 65535.0;
}

// The quad's axes in the world for one particle: `right` and `up` span it (unit length). True for a
// stretched quad, `stretch` long along `up` (the velocity).
bool ParticleAxes(ParticleInstance particle, out float3 right, out float3 up, out float stretch)
{
	const float3 cameraRight = normalize(mul(g_View.InverseView, float4(1.0, 0.0, 0.0, 0.0)).xyz);
	const float3 cameraUp = normalize(mul(g_View.InverseView, float4(0.0, 1.0, 0.0, 0.0)).xyz);
	const bool orthographic = (g_View.ViewFlags & ViewFlagOrthographic) != 0;
	const float3 cameraBack = normalize(mul(g_View.InverseView, float4(0.0, 0.0, 1.0, 0.0)).xyz);
	const float3 toCamera = orthographic ? cameraBack : normalize(g_View.CameraPosition - particle.Position);
	float s;
	float c;
	sincos(particle.Rotation, s, c);
	stretch = particle.Size;

	if (g_Draw.Mode == ParticleModeStretched)
	{
		const float speed = sqrt(dot(particle.Velocity, particle.Velocity));
		if (speed > 1e-5)
		{
			const float3 axis = particle.Velocity / speed;
			const float3 side = cross(axis, toCamera);
			const float sideLength = sqrt(dot(side, side));
			if (sideLength > 1e-4)
			{
				right = side / sideLength;
				up = axis;
				stretch = particle.Size * g_Draw.LengthScale + speed * g_Draw.SpeedScale;
				return true;
			}
		}
	}
	else if (g_Draw.Mode == ParticleModeHorizontal)
	{
		// Flat on the XZ plane, facing +Y; the texture's top points to -Z at rotation 0.
		right = float3(c, 0.0, -s);
		up = float3(-s, 0.0, -c);
		return false;
	}
	else if (g_Draw.Mode == ParticleModeVertical)
	{
		// Upright (+Y), turned towards the camera about +Y.
		float3 facing = float3(toCamera.x, 0.0, toCamera.z);
		const float facingLength = sqrt(dot(facing, facing));
		const float3 flatRight = facingLength > 1e-4 ? cross(float3(0.0, 1.0, 0.0), facing / facingLength) : cameraRight;
		right = c * flatRight + s * float3(0.0, 1.0, 0.0);
		up = -s * flatRight + c * float3(0.0, 1.0, 0.0);
		return false;
	}

	// Camera-facing in the camera's plane (also the fallback of a stretched particle that does not move).
	right = c * cameraRight + s * cameraUp;
	up = -s * cameraRight + c * cameraUp;
	return false;
}

VSOutput MainVS(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	static const float2 corners[6] = { float2(-0.5, -0.5), float2(0.5, -0.5), float2(0.5, 0.5), float2(-0.5, -0.5), float2(0.5, 0.5), float2(-0.5, 0.5) };
	const ParticleInstance particle = g_Instances[g_Draw.FirstInstance + instanceID];
	const float2 corner = corners[vertexID];

	float3 right;
	float3 up;
	float stretch;
	float3 world;
	if (ParticleAxes(particle, right, up, stretch))
	{
		// The head at the particle, the tail behind it along the velocity.
		world = particle.Position + right * (corner.x * particle.Size) + up * ((corner.y - 0.5) * stretch);
	}
	else
	{
		world = particle.Position + (right * corner.x + up * corner.y) * particle.Size;
	}

	const float2 uv0 = UnpackUV(particle.UV0);
	const float2 uv1 = UnpackUV(particle.UV1);
	VSOutput output;
	output.Position = mul(g_View.ViewProjection, float4(world, 1.0));
	output.UV = float2(lerp(uv0.x, uv1.x, corner.x + 0.5), lerp(uv0.y, uv1.y, 0.5 - corner.y));
	const float4 color = UnpackColor(particle.Color);
	output.Color = float4(color.rgb * g_Draw.Intensity, color.a);
	output.Fog = FogOpacity(world);
	return output;
}

float4 MainPS(VSOutput input) : SV_Target0
{
	const float4 color = g_Texture.Sample(g_Sampler, input.UV) * input.Color;
	if ((g_Draw.Flags & ParticleFlagAdditive) != 0)
		return float4(color.rgb * color.a * (1.0 - input.Fog), 0.0); // fog takes its light away
	return float4(lerp(color.rgb, g_View.FogColor, input.Fog), color.a);
}
