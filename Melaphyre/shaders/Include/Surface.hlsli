#ifndef MP_SURFACE_HLSLI
#define MP_SURFACE_HLSLI

// Surfaces (Docs/Design/Materials.md §2.3, §3): what a pixel of a mesh offers (SurfaceInput), what the
// passes shade (SurfaceOutput), the engine's default surface from the material's properties, and the
// hook for user surface shaders: with MP_CUSTOM_SURFACE=1 the generated UserSurface.hlsl (the shader's
// property declarations and its code, which defines Surface()) is included and runs after the defaults.
// Needs SceneBindings.hlsli with MP_BIND_FRAME and MP_BIND_MATERIAL (and MP_BIND_VIEW and
// MP_BIND_LIGHTING in the forward pass), MaterialSampling.hlsli, and MP_SURFACE_PASS set by the pass.

#include "Common.hlsli"
#include "ColorSpace.hlsli"
#include "Noise.hlsli"

#define MP_SHADING_MODEL_LIT 0
#define MP_SHADING_MODEL_UNLIT 1

#define MP_SURFACE_PASS_FORWARD 0
#define MP_SURFACE_PASS_DEPTH 1
#define MP_SURFACE_PASS_SHADOW 2

#ifndef MP_SHADING_MODEL
	#define MP_SHADING_MODEL MP_SHADING_MODEL_LIT
#endif
#ifndef MP_CUSTOM_SURFACE
	#define MP_CUSTOM_SURFACE 0
#endif
#ifndef MP_SURFACE_PASS
	#error "MP_SURFACE_PASS must be set by the pass before including Surface.hlsli"
#endif

// What the surface function reads.
struct SurfaceInput
{
	float3 WorldPosition;
	float3 Normal;         // world vertex normal (unit), flipped towards the viewer on back faces
	float3 Tangent;        // world (unit)
	float3 Bitangent;      // world, with the tangent's sign
	float2 UV0;
	float2 UV1;
	float2 UV;             // the base colour map's UV set through the material's tiling, offset and rotation
	float4 Color;          // vertex colour (white for meshes without colours)
	float3 ViewDirection;  // surface to camera (unit); the normal in the shadow pass
	float4 ScreenPosition; // SV_Position: pixel centre and depth
	float3 ObjectOrigin;   // the entity's world position
	float Time;            // seconds, the renderer's shader time
	bool IsFrontFace;
};

// What the passes shade. The engine fills it from the material's properties first (DefaultSurface).
struct SurfaceOutput
{
	float3 Albedo;     // linear base colour
	float Alpha;       // opacity: the cutoff test of Mask materials, the blend of Blend materials
	float3 Normal;     // world-space shading normal (normalized by the engine)
	float Metallic;    // 0..1
	float Roughness;   // perceptual, 0..1
	float Occlusion;   // ambient occlusion of indirect light, 0..1
	float3 Emission;   // linear HDR, added after lighting
};

// A tangent-space normal from a normal map sample: X and Y from the map, Z rebuilt from them. Two-channel
// (BC5) maps sample B as 0, and unit-length RGB maps give the same Z (Docs/Design/AssetPipeline.md §4.2).
// Surface shaders that sample normal maps of their own use it too.
float3 UnpackNormalMap(float4 value)
{
	float3 normal;
	normal.xy = value.xy * 2.0 - 1.0;
	normal.z = sqrt(saturate(1.0 - dot(normal.xy, normal.xy)));
	return normal;
}

// A tangent-space normal (UnpackNormalMap of a normal map sample) in world space.
float3 TangentToWorld(SurfaceInput input, float3 tangentNormal)
{
	return normalize(input.Tangent * tangentNormal.x + input.Bitangent * tangentNormal.y + input.Normal * tangentNormal.z + 1e-12);
}

// The first directional light: the direction towards it and its linear colour times its intensity.
// False (no light) when the scene has none, and always in the depth and shadow passes.
bool GetMainLight(out float3 direction, out float3 color)
{
#if MP_SURFACE_PASS == MP_SURFACE_PASS_FORWARD
	for (uint index = 0; index < g_View.LightCount; ++index)
	{
		const LightData light = g_Lights[index];
		if ((light.TypeAndShadow & 0xFFu) == LightTypeDirectional)
		{
			direction = -light.Direction;
			color = light.Color / MP_PI;
			return true;
		}
	}
#endif
	direction = float3(0.0, 1.0, 0.0);
	color = float3(0.0, 0.0, 0.0);
	return false;
}

#if MP_SURFACE_PASS != MP_SURFACE_PASS_SHADOW
// Surface to camera; orthographic views look along the camera's axis.
float3 SurfaceViewDirection(float3 worldPosition)
{
	if ((g_View.ViewFlags & ViewFlagOrthographic) != 0)
		return normalize(float3(g_View.InverseView[0][2], g_View.InverseView[1][2], g_View.InverseView[2][2]));
	return normalize(g_View.CameraPosition - worldPosition + 1e-12);
}
#endif

// The translation column of a world matrix.
float3 MatrixOrigin(float4x4 world)
{
	return float3(world[0][3], world[1][3], world[2][3]);
}

SurfaceInput MakeSurfaceInput(MeshVaryings varyings, bool isFrontFace, float3 objectOrigin)
{
	SurfaceInput input;
	const float faceSign = isFrontFace ? 1.0 : -1.0;
	input.WorldPosition = varyings.WorldPosition;
	input.Normal = normalize(varyings.Normal + 1e-12) * faceSign;
	input.Tangent = normalize(varyings.Tangent.xyz + 1e-12);
	input.Bitangent = cross(input.Normal, input.Tangent) * varyings.Tangent.w;
	input.UV0 = varyings.UV0;
	input.UV1 = varyings.UV1;
	input.UV = MaterialUV(MaterialSlotBaseColor, varyings.UV0, varyings.UV1);
	input.Color = varyings.Color;
#if MP_SURFACE_PASS == MP_SURFACE_PASS_SHADOW
	input.ViewDirection = input.Normal;
#else
	input.ViewDirection = SurfaceViewDirection(varyings.WorldPosition);
#endif
	input.ScreenPosition = varyings.Position;
	input.ObjectOrigin = objectOrigin;
	input.Time = g_Frame.Time;
	input.IsFrontFace = isFrontFace;
	return input;
}

// The material's properties as a surface: base colour × map × vertex colour, metallic-roughness, the
// normal map, occlusion and emission.
SurfaceOutput DefaultSurface(SurfaceInput input)
{
	SurfaceOutput output;
	const float4 vertexColor = (g_Material.MaterialFlags & MaterialFlagVertexColor) != 0 ? input.Color : float4(1.0, 1.0, 1.0, 1.0);
	const float4 baseColor = g_Material.BaseColorFactor * vertexColor * g_BaseColorMap.Sample(g_BaseColorSampler, input.UV);
	output.Albedo = baseColor.rgb;
	output.Alpha = baseColor.a;
	output.Emission = g_Material.EmissiveFactor * g_EmissiveMap.Sample(g_EmissiveSampler, MaterialUV(MaterialSlotEmissive, input.UV0, input.UV1)).rgb;
#if MP_SHADING_MODEL == MP_SHADING_MODEL_UNLIT
	output.Normal = input.Normal;
	output.Metallic = 0.0;
	output.Roughness = 1.0;
	output.Occlusion = 1.0;
#else
	// Metallic-roughness (G = roughness, B = metallic).
	const float4 metallicRoughness = g_MetallicRoughnessMap.Sample(g_MetallicRoughnessSampler, MaterialUV(MaterialSlotMetallicRoughness, input.UV0, input.UV1));
	output.Metallic = g_Material.Metallic * metallicRoughness.b;
	output.Roughness = g_Material.Roughness * metallicRoughness.g;
	float3 tangentNormal = UnpackNormalMap(g_NormalMap.Sample(g_NormalSampler, MaterialUV(MaterialSlotNormal, input.UV0, input.UV1)));
	tangentNormal.xy *= g_Material.NormalScale;
	output.Normal = TangentToWorld(input, tangentNormal);
	output.Occlusion = lerp(1.0, g_OcclusionMap.Sample(g_OcclusionSampler, MaterialUV(MaterialSlotOcclusion, input.UV0, input.UV1)).r, g_Material.OcclusionStrength);
#endif
	return output;
}

#if MP_CUSTOM_SURFACE
	#include "UserSurface.hlsl"
#endif

SurfaceOutput EvaluateSurface(SurfaceInput input)
{
	SurfaceOutput output = DefaultSurface(input);
#if MP_CUSTOM_SURFACE
	Surface(input, output);
#endif
	return output;
}

#endif
