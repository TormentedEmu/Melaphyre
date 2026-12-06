#ifndef MP_SHADER_INTEROP_PARTICLES_H
#define MP_SHADER_INTEROP_PARTICLES_H

#include "ShaderInterop/InteropBase.h"

// Instances and push constants of the particle renderer (Docs/Design/Particles.md §6, Particles/Particles.hlsl).
// Renderer/ParticleRenderer.cpp checks sizes and offsets.

MP_INTEROP_CONSTANT(uint, ParticleModeBillboard, 0u)
MP_INTEROP_CONSTANT(uint, ParticleModeStretched, 1u)
MP_INTEROP_CONSTANT(uint, ParticleModeHorizontal, 2u)
MP_INTEROP_CONSTANT(uint, ParticleModeVertical, 3u)
MP_INTEROP_CONSTANT(uint, ParticleFlagAdditive, 1u << 0) // premultiply: the pipeline adds One x source

MP_INTEROP_BEGIN

	// One particle: a quad built in the vertex shader around a world position.
	struct ParticleInstance
	{
		float3 Position; // 0: world space centre (stretched billboards: the head)
		float Size;      // 12: world units (the quad's width)
		float3 Velocity; // 16: world units per second (stretched billboards)
		float Rotation;  // 28: radians, counterclockwise as seen from the camera (horizontal: about +Y)
		uint Color;      // 32: RGBA8, sRGB, straight alpha
		uint UV0;        // 36: u0 | v0 << 16 (16-bit UNORM, the frame's top-left in the texture)
		uint UV1;        // 40: u1 | v1 << 16 (its bottom-right)
		uint Padding0;   // 44
	}; // 48

	struct ParticleDrawConstants
	{
		uint FirstInstance; // 0
		uint Mode;          // 4: ParticleMode*
		uint Flags;         // 8: ParticleFlag*
		float Intensity;    // 12: multiplies the colour (HDR)
		float LengthScale;  // 16: stretched: length = size x LengthScale + speed x SpeedScale
		float SpeedScale;   // 20
		float Padding0;     // 24
		float Padding1;     // 28
	}; // 32

MP_INTEROP_END

#endif
