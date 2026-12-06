// Forward physically based shading (Docs/Design/SceneRenderer.md §11 passes 5 and 7, §12-§14).
// MP_ALPHA_MODE: 0 opaque, 1 mask (discard below the cutoff), 2 blend (straight alpha, transparent
// pass). MP_DIFFUSE_BURLEY=1 selects Burley diffuse. The opaque pass tests GreaterEqual against the
// prepass depth without writing it, so the vertex position computation is shared and `precise`.

#ifndef MP_ALPHA_MODE
	#define MP_ALPHA_MODE 0
#endif

#define MP_BIND_FRAME
#define MP_BIND_VIEW
#define MP_BIND_LIGHTING
#define MP_BIND_MATERIAL
#include "SceneBindings.hlsli"
#include "MeshVertex.hlsli"
#include "MaterialSampling.hlsli"
#include "Lighting.hlsli"

struct VSOutput
{
	float4 Position : SV_Position;
	[[vk::location(0)]] float3 WorldPosition : POSITION;
	[[vk::location(1)]] float3 Normal : NORMAL;
	[[vk::location(2)]] float4 Tangent : TANGENT;
	[[vk::location(3)]] float2 UV0 : TEXCOORD0;
	[[vk::location(4)]] float2 UV1 : TEXCOORD1;
	[[vk::location(5)]] float4 Color : COLOR0;
};

VSOutput MainVS(MeshVertexInput input)
{
	VSOutput output;
	TransformPosition(input.Position, output.WorldPosition, output.Position);
	TransformTangentFrame(input.Normal, input.Tangent, output.Normal, output.Tangent);
	output.UV0 = input.UV0;
	output.UV1 = input.UV1;
	output.Color = input.Color;
	return output;
}

float3 DebugColor(uint mode, Surface s, float3 baseColor, float metallic, float aoTerm)
{
	switch (mode)
	{
		case DebugViewBaseColor: return baseColor;
		case DebugViewNormal: return s.N * 0.5 + 0.5;
		case DebugViewAmbientOcclusion: return aoTerm.xxx;
		case DebugViewCascades:
		{
			const float3 colors[4] = { float3(1.0, 0.2, 0.2), float3(0.2, 1.0, 0.2), float3(0.2, 0.4, 1.0), float3(1.0, 1.0, 0.2) };
			return s.ViewDepth < g_View.ShadowDistance ? colors[SelectCascade(s.ViewDepth)] * baseColor : baseColor * 0.25;
		}
		case DebugViewRoughness: return s.PerceptualRoughness.xxx;
		default: return metallic.xxx;
	}
}

float4 MainPS(VSOutput input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
	// Base colour and alpha.
	const float2 baseUV = MaterialUV(MaterialSlotBaseColor, input.UV0, input.UV1);
	float4 baseColor = g_Material.BaseColorFactor * input.Color * g_BaseColorMap.Sample(g_BaseColorSampler, baseUV);
#if MP_ALPHA_MODE == 1
	if (baseColor.a < g_Material.AlphaCutoff)
		discard;
	baseColor.a = 1.0;
#elif MP_ALPHA_MODE == 0
	baseColor.a = 1.0;
#endif

	// Metallic-roughness (G = roughness, B = metallic).
	const float4 metallicRoughness = g_MetallicRoughnessMap.Sample(g_MetallicRoughnessSampler, MaterialUV(MaterialSlotMetallicRoughness, input.UV0, input.UV1));
	const float metallic = saturate(g_Material.Metallic * metallicRoughness.b);
	const float perceptualRoughness = clamp(g_Material.Roughness * metallicRoughness.g, MinPerceptualRoughness, 1.0);

	// Normals: the interpolated vertex frame, flipped for back faces (double-sided materials).
	const float faceSign = isFrontFace ? 1.0 : -1.0;
	const float3 vertexNormal = normalize(input.Normal + 1e-12) * faceSign;
	const float3 tangent = normalize(input.Tangent.xyz + 1e-12);
	const float3 bitangent = cross(vertexNormal, tangent) * input.Tangent.w;
	// X and Y from the map, Z rebuilt from them: two-channel (BC5) normal maps read B as 0, and unit-length
	// RGB maps give the same Z (Docs/Design/AssetPipeline.md §4.2).
	float3 tangentNormal;
	tangentNormal.xy = g_NormalMap.Sample(g_NormalSampler, MaterialUV(MaterialSlotNormal, input.UV0, input.UV1)).xy * 2.0 - 1.0;
	tangentNormal.z = sqrt(saturate(1.0 - dot(tangentNormal.xy, tangentNormal.xy)));
	tangentNormal.xy *= g_Material.NormalScale;
	const float3 N = normalize(tangent * tangentNormal.x + bitangent * tangentNormal.y + vertexNormal * tangentNormal.z + 1e-12);

	// Occlusion: the material's map and screen-space AO (opaque surfaces only), indirect light only.
	const float materialOcclusion = lerp(1.0, g_OcclusionMap.Sample(g_OcclusionSampler, MaterialUV(MaterialSlotOcclusion, input.UV0, input.UV1)).r, g_Material.OcclusionStrength);
	float aoTerm = 1.0;
#if MP_ALPHA_MODE != 2
	if ((g_View.ViewFlags & ViewFlagAmbientOcclusion) != 0)
		aoTerm = pow(saturate(g_AmbientOcclusion.Load(int3(input.Position.xy, 0))), g_View.AOIntensity);
#endif

	Surface s;
	s.Position = input.WorldPosition;
	s.N = N;
	s.GeometricNormal = vertexNormal;
	const float3 toEye = g_View.CameraPosition - input.WorldPosition;
	s.V = (g_View.ViewFlags & ViewFlagOrthographic) != 0 ? normalize(float3(g_View.InverseView[0][2], g_View.InverseView[1][2], g_View.InverseView[2][2])) : normalize(toEye + 1e-12);
	s.DiffuseColor = baseColor.rgb * (1.0 - metallic);
	s.F0 = lerp(float3(0.04, 0.04, 0.04), baseColor.rgb, metallic);
	s.PerceptualRoughness = perceptualRoughness;
	s.Alpha = perceptualRoughness * perceptualRoughness;
	s.NoV = max(dot(N, s.V), 1e-4);
	s.DFG = g_BRDFLut.SampleLevel(g_LinearClamp, float2(s.NoV, perceptualRoughness), 0.0);
	s.EnergyCompensation = 1.0 + s.F0 * (1.0 / max(s.DFG.x + s.DFG.y, 1e-4) - 1.0);
	s.Occlusion = min(materialOcclusion, aoTerm);
	s.ViewDepth = -mul(g_View.View, float4(input.WorldPosition, 1.0)).z;
	s.Pixel = input.Position.xy;

	if (g_View.DebugView != DebugViewNone)
		return float4(DebugColor(g_View.DebugView, s, baseColor.rgb, metallic, aoTerm), baseColor.a);

	const bool receiveShadows = (g_Draw.DrawFlags & DrawFlagReceiveShadows) != 0;
	float3 color = EvaluateLights(s, receiveShadows) + EvaluateEnvironment(s);
	color += g_Material.EmissiveFactor * g_EmissiveMap.Sample(g_EmissiveSampler, MaterialUV(MaterialSlotEmissive, input.UV0, input.UV1)).rgb;
	// Half-float targets: keep large values finite.
	return float4(min(color, 65504.0), baseColor.a);
}
