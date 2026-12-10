// Forward shading of surfaces (Docs/Design/SceneRenderer.md §11 passes 5 and 7, §12-§14;
// Docs/Design/Materials.md §3). MP_SHADING_MODEL: 0 lit (physically based), 1 unlit (albedo + emission).
// MP_ALPHA_MODE: 0 opaque, 1 mask (discard below the cutoff), 2 blend (straight alpha, transparent
// pass). MP_DIFFUSE_BURLEY=1 selects Burley diffuse. MP_CUSTOM_SURFACE=1 compiles a user surface shader
// into the pixel shader. The opaque pass tests GreaterEqual against the prepass depth without writing
// it, so the vertex position computation is shared and `precise`.

#ifndef MP_ALPHA_MODE
	#define MP_ALPHA_MODE 0
#endif

#define MP_SURFACE_PASS MP_SURFACE_PASS_FORWARD
#define MP_BIND_FRAME
#define MP_BIND_VIEW
#define MP_BIND_LIGHTING
#define MP_BIND_MATERIAL
#include "SceneBindings.hlsli"
#include "MeshVertex.hlsli"
#include "MaterialSampling.hlsli"
#include "Lighting.hlsli"
#include "Fog.hlsli"
#include "Surface.hlsli"

MeshVaryings MainVS(MeshVertexInput input, uint instanceID : SV_InstanceID)
{
	return TransformMeshVertex(input, instanceID);
}

// Colours of LOD levels 0-7 in the LOD debug view (objects outside a LOD group are grey).
float3 LODColor(uint levelPlusOne)
{
	const float3 colors[8] = { float3(0.2, 0.9, 0.2), float3(0.95, 0.85, 0.15), float3(0.95, 0.45, 0.1), float3(0.9, 0.15, 0.15),
		float3(0.75, 0.2, 0.85), float3(0.2, 0.45, 0.95), float3(0.2, 0.85, 0.85), float3(0.95, 0.95, 0.95) };
	return levelPlusOne == 0 ? float3(0.35, 0.35, 0.35) : colors[(levelPlusOne - 1) & 7];
}

float3 DebugColor(uint mode, ShadingSurface s, float3 baseColor, float metallic, float aoTerm, InstanceData instance)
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
		case DebugViewLODLevel: return LODColor(InstanceLODLevel(instance)) * (0.35 + 0.65 * saturate(dot(s.N, normalize(float3(0.3, 0.9, 0.4)))));
		default: return metallic.xxx;
	}
}

float4 MainPS(MeshVaryings input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
	const InstanceData instance = LoadInstance(input.InstanceIndex);
	const SurfaceInput surfaceInput = MakeSurfaceInput(input, isFrontFace, InstanceOrigin(instance));
	const SurfaceOutput surface = EvaluateSurface(surfaceInput);

	// Alpha.
	float alpha = surface.Alpha;
#if MP_ALPHA_MODE == 1
	if (alpha < g_Material.AlphaCutoff)
		discard;
	alpha = 1.0;
#elif MP_ALPHA_MODE == 0
	alpha = 1.0;
#endif

#if MP_SHADING_MODEL == MP_SHADING_MODEL_UNLIT
	if (g_View.DebugView == DebugViewNormal)
		return float4(surfaceInput.Normal * 0.5 + 0.5, alpha);
	if (g_View.DebugView == DebugViewLODLevel)
		return float4(LODColor(InstanceLODLevel(instance)), alpha);
	if (g_View.DebugView != DebugViewNone)
		return float4(surface.Albedo, alpha);
	// Half-float targets: keep large values finite.
	return float4(min(ApplyFog(surface.Albedo + surface.Emission, input.WorldPosition), 65504.0), alpha);
#else
	const float metallic = saturate(surface.Metallic);
	const float perceptualRoughness = clamp(surface.Roughness, MinPerceptualRoughness, 1.0);
	const float3 N = normalize(surface.Normal + 1e-12);

	// Occlusion: the surface's (the material's map) and screen-space AO (opaque surfaces only), indirect
	// light only.
	float aoTerm = 1.0;
	#if MP_ALPHA_MODE != 2
	if ((g_View.ViewFlags & ViewFlagAmbientOcclusion) != 0)
		aoTerm = pow(saturate(g_AmbientOcclusion.Load(int3(input.Position.xy, 0))), g_View.AOIntensity);
	#endif

	ShadingSurface s;
	s.Position = input.WorldPosition;
	s.N = N;
	s.GeometricNormal = surfaceInput.Normal;
	s.V = surfaceInput.ViewDirection;
	s.DiffuseColor = surface.Albedo * (1.0 - metallic);
	s.F0 = lerp(float3(0.04, 0.04, 0.04), surface.Albedo, metallic);
	s.PerceptualRoughness = perceptualRoughness;
	s.Alpha = perceptualRoughness * perceptualRoughness;
	s.NoV = max(dot(N, s.V), 1e-4);
	s.DFG = g_BRDFLut.SampleLevel(g_LinearClamp, float2(s.NoV, perceptualRoughness), 0.0);
	s.EnergyCompensation = 1.0 + s.F0 * (1.0 / max(s.DFG.x + s.DFG.y, 1e-4) - 1.0);
	s.Occlusion = min(saturate(surface.Occlusion), aoTerm);
	s.ViewDepth = -mul(g_View.View, float4(input.WorldPosition, 1.0)).z;
	s.Pixel = input.Position.xy;

	if (g_View.DebugView != DebugViewNone)
		return float4(DebugColor(g_View.DebugView, s, surface.Albedo, metallic, aoTerm, instance), alpha);

	const bool receiveShadows = (instance.Flags & InstanceFlagReceiveShadows) != 0;
	float3 color = EvaluateLights(s, receiveShadows) + EvaluateEnvironment(s);
	color = ApplyFog(color + surface.Emission, input.WorldPosition);
	// Half-float targets: keep large values finite.
	return float4(min(color, 65504.0), alpha);
#endif
}
