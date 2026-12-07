#ifndef MP_SHADER_INTEROP_PASS_CONSTANTS_H
#define MP_SHADER_INTEROP_PASS_CONSTANTS_H

#include "ShaderInterop/InteropBase.h"

// Push constants of the full-screen, compute, overlay and IBL passes. Push-constant structs only
// need sizes that are multiples of 4 (at most 128 bytes); Renderer/ShaderInterop.cpp checks them.

MP_INTEROP_CONSTANT(uint, BloomFlagFirstPass, 1u << 0)
MP_INTEROP_CONSTANT(uint, BloomFlagAutoExposure, 1u << 1)

MP_INTEROP_CONSTANT(uint, CompositeFlagAutoExposure, 1u << 0)
MP_INTEROP_CONSTANT(uint, CompositeFlagBloom, 1u << 1)
MP_INTEROP_CONSTANT(uint, CompositeFlagLumaInAlpha, 1u << 2)

MP_INTEROP_CONSTANT(uint, AOFlagOrthographic, 1u << 0)
MP_INTEROP_CONSTANT(uint, AOFlagHalfResolution, 1u << 1)

MP_INTEROP_CONSTANT(uint, TextFlagWorldSpace, 1u << 0)

MP_INTEROP_CONSTANT(uint, IconLight, 0)
MP_INTEROP_CONSTANT(uint, IconCamera, 1)
MP_INTEROP_CONSTANT(uint, IconAudio, 2)
MP_INTEROP_CONSTANT(uint, IconParticles, 3)

MP_INTEROP_BEGIN

	struct BloomConstants
	{
		float2 SourceTexelSize;   // 0
		float Threshold;          // 8
		float Knee;               // 12
		float FilterRadius;       // 16: upsampling tent radius in source texels
		uint Flags;               // 20
		float ExposureMultiplier; // 24: 2^Exposure (manual part)
		uint Padding0;            // 28
	}; // 32

	struct HistogramConstants
	{
		uint2 InputSize;            // 0
		float MinLogLuminance;      // 8
		float InvLogLuminanceRange; // 12
	}; // 16

	struct ExposureConstants
	{
		float MinLogLuminance;   // 0
		float LogLuminanceRange; // 4
		float DeltaTime;         // 8
		float SpeedBrighten;     // 12: adaptation speed when the scene got brighter
		float SpeedDarken;       // 16
		float LowPercentile;     // 20
		float HighPercentile;    // 24
		float KeyValue;          // 28
		float MinEV;             // 32
		float MaxEV;             // 36
		uint Reset;              // 40: jump to the target
		uint Padding0;           // 44
	}; // 48

	struct CompositeConstants
	{
		float ExposureMultiplier; // 0: 2^Exposure (manual part)
		float BloomIntensity;     // 4
		float Gamma;              // 8
		uint Flags;               // 12
	}; // 16

	struct FXAAConstants
	{
		float2 InvTextureSize;  // 0
		float Subpixel;         // 8
		float EdgeThreshold;    // 12
		float EdgeThresholdMin; // 16
		uint Padding0;          // 20
	}; // 24

	struct AODepthConstants
	{
		float4 DepthUnpack; // 0: as ViewConstants::DepthUnpack
		uint2 SourceSize;   // 16: the size of the source level
		uint SourceMip;     // 24: 0 = SceneDepth (device depth); > 0 = view depth mip
		uint Flags;         // 28: AOFlag*
		float FalloffMul;   // 32: mip filter weight = saturate(delta * FalloffMul + FalloffAdd)
		float FalloffAdd;   // 36
		uint Padding0;      // 40
		uint Padding1;      // 44
	}; // 48

	struct GTAOConstants
	{
		float2 ViewportPixelSize;      // 0: 1 / AO target size
		float2 NDCToViewMul;           // 8
		float2 NDCToViewAdd;           // 16
		float EffectRadius;            // 24
		float EffectFalloffRange;      // 28
		float RadiusMultiplier;        // 32
		float SampleDistributionPower; // 36
		float FinalValuePower;         // 40
		float DepthMipSamplingOffset;  // 44
		uint SliceCount;               // 48
		uint StepsPerSlice;            // 52
		float DenoiseBlurBeta;         // 56
		uint Flags;                    // 60: AOFlag*
	}; // 64

	struct AOFilterConstants
	{
		float4 DepthUnpack;     // 0: as ViewConstants::DepthUnpack (full-resolution depth of the upsample)
		float2 SourceTexelSize; // 16: of the AO term
		float2 TargetTexelSize; // 24
		uint Flags;             // 32: AOFlag*
		float DenoiseBlurBeta;  // 36
		uint Padding0;          // 40
		uint Padding1;          // 44
	}; // 48

	struct IBLConstants
	{
		uint Face;                   // 0
		uint SampleCount;            // 4
		float PerceptualRoughness;   // 8
		float SourceTexelSolidAngle; // 12
		float SourceMipCount;        // 16
		float FaceSize;              // 20
		uint SourceFaceSize;         // 24
		uint Padding0;               // 28
	}; // 32

	struct GridConstants
	{
		float4 Plane;        // 0: xy = camera xz, z = half size of the grid quad, w = fade distance
		float MinorCell;     // 16
		float MajorCell;     // 20
		float LineWidth;     // 24: pixels
		float Opacity;       // 28
	}; // 32

	// Mesh overlays draw instances like the scene passes (InstanceData through the instance index list).
	struct OverlayDrawConstants
	{
		float4 Color;       // 0: selection mask value in x (SelectionMask), sRGB colour (Wireframe)
		uint FirstInstance; // 16
		uint Padding0;      // 20
		uint Padding1;      // 24
		uint Padding2;      // 28
	}; // 32

	struct OutlineConstants
	{
		float4 Color;      // 0: sRGB, alpha = opacity of visible parts
		float4 ChildColor; // 16
		float Thickness;   // 32: pixels
		float OccludedAlpha; // 36
		uint Padding0;     // 40
		uint Padding1;     // 44
	}; // 48

	struct LineDrawConstants
	{
		uint FirstSegment; // 0
		float AntiAlias;   // 4: fade width in pixels
		uint Padding0;     // 8
		uint Padding1;     // 12
	}; // 16

	// One debug line (structured buffer).
	struct LineSegment
	{
		float3 Start; // 0
		uint Color;   // 12: RGBA8, sRGB
		float3 End;   // 16
		float Width;  // 28: pixels
	}; // 32

	struct TextDrawConstants
	{
		float4x4 World;  // 0: world-space text: the entity's world matrix; screen-space text: identity
		uint Flags;      // 64: TextFlag*
		uint FirstGlyph; // 68
		uint Padding0;   // 72
		uint Padding1;   // 76
	}; // 80

	// One glyph quad (structured buffer). Screen space: pixels from the top-left of the viewport;
	// world space: the entity's local XY plane in metres with y pointing down (the shader flips it).
	struct TextGlyph
	{
		float4 Rect;   // 0: x0, y0, x1, y1
		float4 UVRect; // 16: u0, v0, u1, v1 in the atlas
		uint Color;    // 32: RGBA8, sRGB
		uint Padding0; // 36
		uint Padding1; // 40
		uint Padding2; // 44
	}; // 48

	struct IconDrawConstants
	{
		float3 Position; // 0: world
		float Size;      // 12: pixels
		float4 Color;    // 16: sRGB
		uint Icon;       // 32: Icon*
		uint PickID;     // 36
		uint Padding0;   // 40
		uint Padding1;   // 44
	}; // 48

	struct BlitConstants
	{
		uint Mode;     // 0: 0 copy, 1 depth, 2 single channel, 3 normals
		float Scale;   // 4
		float Bias;    // 8
		uint Padding0; // 12
	}; // 16

MP_INTEROP_END

#endif
