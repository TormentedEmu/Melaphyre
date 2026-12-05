#ifndef MP_SHADER_INTEROP_LIGHT_DATA_H
#define MP_SHADER_INTEROP_LIGHT_DATA_H

#include "ShaderInterop/InteropBase.h"

MP_INTEROP_CONSTANT(uint, LightTypeDirectional, 0)
MP_INTEROP_CONSTANT(uint, LightTypePoint, 1)
MP_INTEROP_CONSTANT(uint, LightTypeSpot, 2)

MP_INTEROP_BEGIN

	// One light of the per-view light buffer (space 1, t0).
	struct LightData
	{
		float3 Position;        // 0 (world)
		float Range;            // 12
		float3 Color;           // 16: pi * linear(Color) * Intensity
		uint TypeAndShadow;     // 28: bits 0-7 type, bits 8-31 shadow index + 1 into the shadow buffer (0 = none)
		float3 Direction;       // 32: the direction the light travels (the entity's forward, -Z)
		float SpotScale;        // 44: 1 / max(1e-3, cos(inner) - cos(outer))
		float SpotOffset;       // 48: -cos(outer) * SpotScale
		float ShadowSoftness;   // 52
		float ShadowBias;       // 56
		float ShadowNormalBias; // 60
	}; // 64

	// A spot or point light shadow (space 1, t4).
	struct ShadowData
	{
		float4x4 ViewProjection;    // 0: spot: world -> shadow clip
		float4 AtlasScaleOffset;    // 64: spot: atlasUV = tileUV * xy + zw
		float NearPlane;            // 80
		float FarPlane;             // 84
		float TexelSizeAtUnitDepth; // 88: 2 * tan(fov / 2) / resolution
		uint Layer;                 // 92: point: cube index; spot: tile index
	}; // 96

MP_INTEROP_END

#endif
