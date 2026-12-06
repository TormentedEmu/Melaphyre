#ifndef MP_SHADER_INTEROP_RENDERER_2D_H
#define MP_SHADER_INTEROP_RENDERER_2D_H

#include "ShaderInterop/InteropBase.h"

// Instances and push constants of the batched 2D renderer (Docs/Design/UI.md §9): world sprites
// (2D/Sprite.hlsl) and UI quads (2D/UI.hlsl). Renderer/Renderer2D.cpp checks sizes and offsets.

MP_INTEROP_CONSTANT(uint, UIQuadFlagText, 1u << 0)       // the texture is an SDF font atlas (red channel)
MP_INTEROP_CONSTANT(uint, UIQuadFlagRadialFill, 1u << 1) // pixels past Fill.x of a turn are discarded
MP_INTEROP_CONSTANT(uint, UIQuadFlagClockwise, 1u << 2)  // the radial fill turns clockwise on screen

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

	// One UI quad: a rectangle in element units placed by the element's 2D affine into canvas pixels
	// (y down), clipped to ClipRect in canvas pixels.
	struct UIQuadInstance
	{
		float4 Rect;        // 0: x0, y0, x1, y1 in element units
		float4 UVRect;      // 16: texture coordinates at (x0, y0) and (x1, y1)
		float4 Transform;   // 32: (a, b, c, d): pixel = (a x + c y, b x + d y) + Translation
		float4 ClipRect;    // 48: x0, y0, x1, y1 in canvas pixels
		float2 Translation; // 64
		uint Color;         // 72: RGBA8, sRGB, straight alpha
		uint Flags;         // 76: UIQuadFlag*
		float4 Fill;        // 80: x = filled fraction of a turn, y = start angle (radians, y down)
	}; // 96

	struct UIDrawConstants
	{
		float4x4 CanvasToClip; // 0: canvas pixels to clip space (the screen, or the Scene view's camera)
		uint FirstInstance;    // 64
		uint Padding0;         // 68
		uint Padding1;         // 72
		uint Padding2;         // 76
	}; // 80

MP_INTEROP_END

#endif
