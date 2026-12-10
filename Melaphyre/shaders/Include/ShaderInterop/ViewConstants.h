#ifndef MP_SHADER_INTEROP_VIEW_CONSTANTS_H
#define MP_SHADER_INTEROP_VIEW_CONSTANTS_H

#include "ShaderInterop/InteropBase.h"

MP_INTEROP_CONSTANT(uint, ViewFlagOrthographic, 1u << 0)
MP_INTEROP_CONSTANT(uint, ViewFlagShadows, 1u << 1)
MP_INTEROP_CONSTANT(uint, ViewFlagEnvironment, 1u << 2)
MP_INTEROP_CONSTANT(uint, ViewFlagAmbientOcclusion, 1u << 3)
MP_INTEROP_CONSTANT(uint, ViewFlagEditor, 1u << 4)
MP_INTEROP_CONSTANT(uint, NoShadowedLight, 0xFFFFFFFFu)

MP_INTEROP_CONSTANT(uint, DebugViewNone, 0)
MP_INTEROP_CONSTANT(uint, DebugViewBaseColor, 1)
MP_INTEROP_CONSTANT(uint, DebugViewNormal, 2)
MP_INTEROP_CONSTANT(uint, DebugViewAmbientOcclusion, 3)
MP_INTEROP_CONSTANT(uint, DebugViewCascades, 4)
MP_INTEROP_CONSTANT(uint, DebugViewRoughness, 5)
MP_INTEROP_CONSTANT(uint, DebugViewMetallic, 6)
MP_INTEROP_CONSTANT(uint, DebugViewLODLevel, 7)

MP_INTEROP_BEGIN

	// Space 1, b0: the camera and the per-view lighting state.
	struct ViewConstants
	{
		float4x4 View;                     // 0
		float4x4 Projection;               // 64
		float4x4 ViewProjection;           // 128
		float4x4 InverseView;              // 192
		float4x4 InverseProjection;        // 256
		float4x4 InverseViewProjection;    // 320
		float3 CameraPosition;             // 384
		float NearClip;                    // 396
		float2 ViewportSize;               // 400
		float2 InvViewportSize;            // 408
		float4 DepthUnpack;                // 416: x = A, y = B (view depth d = 1 / (z * A + B)); z = ortho near; w = ortho far
		uint LightCount;                   // 432
		uint ShadowedDirectionalLight;     // 436: index into the light buffer or NoShadowedLight
		uint ViewFlags;                    // 440
		uint DebugView;                    // 444
		float EnvironmentIntensity;        // 448
		float EnvironmentRotation;         // 452: radians about +Y
		float PrefilteredMipCount;         // 456
		float SkyboxBlur;                  // 460
		float AOIntensity;                 // 464
		float ShadowDistance;              // 468
		float CascadeBlendFraction;        // 472
		float MaxShadowFilterTexels;       // 476
		float4x4 CascadeViewProjection[4]; // 480
		float4 CascadeSplits;              // 736: view distance where cascade i ends
		float4 CascadeTexelWorldSize;      // 752
		float4 CascadeDepthRange;          // 768: world depth covered by cascade i
		float4 ShadowMapParams;            // 784: cascade resolution, 1 / cascade resolution, spot tile resolution, point resolution
		// Fog (Include/Fog.hlsli); FogDensity 0: none.
		float3 FogColor;                   // 800: linear radiance
		float FogDensity;                  // 812: per metre, at and below FogHeight
		float FogHeight;                   // 816: world Y
		float FogHeightFalloff;            // 820: per metre above FogHeight; 0: as dense everywhere
		float FogStartDistance;            // 824
		float FogMaxOpacity;               // 828
		float FogSkyOpacity;               // 832: how much of the fog covers the skybox
		float3 FogPadding;                 // 836
	}; // 848

MP_INTEROP_END

#endif
