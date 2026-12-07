#ifndef MP_SCENE_BINDINGS_HLSLI
#define MP_SCENE_BINDINGS_HLSLI

// Scene-pass bindings (Docs/Design/SceneRenderer.md §7): space 0 = frame, space 1 = view (and the
// per-draw push constants), space 2 = material. Shaders define the groups they use before including
// this file, so every declared resource exists in the pipeline's binding layouts:
//   MP_BIND_FRAME     space 0: FrameConstants, BRDF LUT, the four shared samplers
//   MP_BIND_LIGHTING  space 1: lights, shadow maps, environment, ambient occlusion
//   MP_BIND_MATERIAL  space 2: MaterialConstants and the five material textures (a surface shader's
//                     generated code declares its parameters at b1 and its textures at t5-t8)
//   MP_BIND_VIEW      space 1: ViewConstants (b0), the DrawConstants push constants and the instance
//                     buffers (t9, t10; MeshInstances.hlsli)

#include "ShaderInterop/FrameConstants.h"
#include "ShaderInterop/ViewConstants.h"
#include "ShaderInterop/MaterialConstants.h"
#include "ShaderInterop/DrawConstants.h"
#include "ShaderInterop/LightData.h"

#ifdef MP_BIND_FRAME
ConstantBuffer<FrameConstants> g_Frame : register(b0, space0);
Texture2D<float2> g_BRDFLut : register(t0, space0);
SamplerState g_LinearClamp : register(s0, space0);
SamplerState g_LinearWrap : register(s1, space0);
SamplerState g_PointClamp : register(s2, space0);
SamplerComparisonState g_ShadowCompare : register(s3, space0);
#endif

#ifdef MP_BIND_VIEW
ConstantBuffer<ViewConstants> g_View : register(b0, space1);
[[vk::push_constant]] ConstantBuffer<DrawConstants> g_Draw;
	#include "MeshInstances.hlsli"
#endif

#ifdef MP_BIND_LIGHTING
StructuredBuffer<LightData> g_Lights : register(t0, space1);
Texture2DArray<float> g_CascadeShadowMap : register(t1, space1);
Texture2D<float> g_SpotShadowAtlas : register(t2, space1);
TextureCubeArray<float> g_PointShadowCubes : register(t3, space1);
StructuredBuffer<ShadowData> g_ShadowData : register(t4, space1);
TextureCube<float4> g_PrefilteredEnvironment : register(t5, space1);
StructuredBuffer<float4> g_EnvironmentSH : register(t6, space1);
Texture2D<float> g_AmbientOcclusion : register(t7, space1);
TextureCube<float4> g_RadianceEnvironment : register(t8, space1);
#endif

#ifdef MP_BIND_MATERIAL
ConstantBuffer<MaterialConstants> g_Material : register(b0, space2);
Texture2D<float4> g_BaseColorMap : register(t0, space2);
Texture2D<float4> g_MetallicRoughnessMap : register(t1, space2);
Texture2D<float4> g_NormalMap : register(t2, space2);
Texture2D<float4> g_OcclusionMap : register(t3, space2);
Texture2D<float4> g_EmissiveMap : register(t4, space2);
SamplerState g_BaseColorSampler : register(s0, space2);
SamplerState g_MetallicRoughnessSampler : register(s1, space2);
SamplerState g_NormalSampler : register(s2, space2);
SamplerState g_OcclusionSampler : register(s3, space2);
SamplerState g_EmissiveSampler : register(s4, space2);
#endif

#endif
