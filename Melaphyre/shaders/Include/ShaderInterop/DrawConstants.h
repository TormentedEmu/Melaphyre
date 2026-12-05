#ifndef MP_SHADER_INTEROP_DRAW_CONSTANTS_H
#define MP_SHADER_INTEROP_DRAW_CONSTANTS_H

#include "ShaderInterop/InteropBase.h"

MP_INTEROP_CONSTANT(uint, DrawFlagMirrored, 1u << 0)
MP_INTEROP_CONSTANT(uint, DrawFlagReceiveShadows, 1u << 1)

MP_INTEROP_BEGIN

	// Push constants of every scene draw (prepass, forward, transparent, overlays of meshes).
	struct DrawConstants
	{
		float4x4 World; // 0
		uint PickID;    // 64: 0 = not pickable
		uint DrawFlags; // 68
	}; // 72

	// Push constants of shadow-map draws.
	struct ShadowDrawConstants
	{
		float4x4 WorldShadowViewProjection; // 0
	}; // 64

MP_INTEROP_END

#endif
