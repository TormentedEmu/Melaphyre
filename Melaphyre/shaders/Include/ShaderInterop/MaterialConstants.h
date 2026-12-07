#ifndef MP_SHADER_INTEROP_MATERIAL_CONSTANTS_H
#define MP_SHADER_INTEROP_MATERIAL_CONSTANTS_H

#include "ShaderInterop/InteropBase.h"

MP_INTEROP_CONSTANT(uint, MaterialFlagVertexColor, 1u << 0) // multiply the base colour by the vertex colour

// Surface shader parameters (space 2, b1): one 16-byte slot per value property, four textures (t5-t8).
MP_INTEROP_CONSTANT(uint, SurfaceTextureFirstSlot, 5)
MP_INTEROP_CONSTANT(uint, SurfaceTextureSlots, 4)

MP_INTEROP_BEGIN

	// Space 2, b0: one static buffer per material.
	struct MaterialConstants
	{
		float4 BaseColorFactor;  // 0: linear rgb, linear a
		float3 EmissiveFactor;   // 16: linear(Emissive) * EmissiveIntensity
		float AlphaCutoff;       // 28
		float Metallic;          // 32
		float Roughness;         // 36: perceptual
		float NormalScale;       // 40
		float OcclusionStrength; // 44
		float3 UVTransformRow0;  // 48: uv' = (dot(row0, (u, v, 1)), dot(row1, (u, v, 1)))
		uint UVSetMask;          // 60: bit i = slot i samples UV1 (0 base, 1 metallic-roughness, 2 normal, 3 occlusion, 4 emissive)
		float3 UVTransformRow1;  // 64
		uint MaterialFlags;      // 76: MaterialFlag*
	}; // 80

MP_INTEROP_END

#endif
