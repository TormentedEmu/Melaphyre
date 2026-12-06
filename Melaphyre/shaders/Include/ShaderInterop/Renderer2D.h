#ifndef MP_SHADER_INTEROP_RENDERER_2D_H
#define MP_SHADER_INTEROP_RENDERER_2D_H

#include "ShaderInterop/InteropBase.h"

// Instances and push constants of the batched 2D renderer (Docs/Design/UI.md §9): world sprites
// (2D/Sprite.hlsl). Renderer/Renderer2D.cpp checks sizes and offsets.

MP_INTEROP_BEGIN

	// One sprite quad: the unit square (0..1 per corner) mapped into the world by a 3x4 matrix.
	struct SpriteInstance
	{
		float4 Row0;   // 0: world = (dot(Row0, p), dot(Row1, p), dot(Row2, p)) with p = (u, v, 0, 1)
		float4 Row1;   // 16
		float4 Row2;   // 32
		float4 UVRect; // 48: texture coordinates at corners (0, 0) and (1, 1)
		float4 Color;  // 64: linear RGB, straight alpha
	}; // 80

	struct SpriteDrawConstants
	{
		uint FirstInstance; // 0
		uint Padding0;      // 4
		uint Padding1;      // 8
		uint Padding2;      // 12
	}; // 16

MP_INTEROP_END

#endif
