#ifndef MP_SHADER_INTEROP_DRAW_CONSTANTS_H
#define MP_SHADER_INTEROP_DRAW_CONSTANTS_H

#include "ShaderInterop/InteropBase.h"

// Per-instance flags (InstanceData::Flags, bits 0-7); bits 8-15 hold the LOD level + 1 (0: no LOD group).
MP_INTEROP_CONSTANT(uint, InstanceFlagMirrored, 1u << 0)
MP_INTEROP_CONSTANT(uint, InstanceFlagReceiveShadows, 1u << 1)
MP_INTEROP_CONSTANT(uint, InstanceLODShift, 8u)
MP_INTEROP_CONSTANT(uint, InstanceLODMask, 0xFFu)

MP_INTEROP_BEGIN

	// One mesh instance (Docs/Design/Instancing.md §3): what every scene pass reads per object, in a
	// structured buffer written once per frame and view. Draws reach their instances through the
	// instance index list (g_InstanceIndices[FirstInstance + SV_InstanceID]).
	struct InstanceData
	{
		float4 WorldRow0; // 0: the rows of the affine world matrix (translation in w)
		float4 WorldRow1; // 16
		float4 WorldRow2; // 32
		uint PickID;      // 48: 0 = not pickable
		uint Flags;       // 52: InstanceFlag*, LOD level
		uint Padding0;    // 56
		uint Padding1;    // 60
	}; // 64

	// Push constants of the depth, forward and transparent draws: where the draw's instances start in the
	// instance index list.
	struct DrawConstants
	{
		uint FirstInstance; // 0
		uint Padding0;      // 4
		uint Padding1;      // 8
		uint Padding2;      // 12
	}; // 16

	// Push constants of shadow-map draws.
	struct ShadowDrawConstants
	{
		float4x4 ShadowViewProjection; // 0
		uint FirstInstance;            // 64
		uint Padding0;                 // 68
		uint Padding1;                 // 72
		uint Padding2;                 // 76
	}; // 80

MP_INTEROP_END

#endif
