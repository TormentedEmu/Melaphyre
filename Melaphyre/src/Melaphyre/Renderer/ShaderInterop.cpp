#include "mppch.h"

#include "ShaderInterop/DrawConstants.h"
#include "ShaderInterop/FrameConstants.h"
#include "ShaderInterop/LightData.h"
#include "ShaderInterop/MaterialConstants.h"
#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/SkinningConstants.h"
#include "ShaderInterop/ViewConstants.h"

#include <nvrhi/nvrhi.h>

#include <cstddef>
#include <type_traits>

// The C++ side of the structures shared with HLSL (Docs/Design/SceneRenderer.md §7.4): every size and
// offset below is the one DXC's default Vulkan layout gives the HLSL declaration. A failing assert
// means the header broke the authoring rules in ShaderInterop/InteropBase.h.

namespace Melaphyre::Interop {

	template<typename T>
	constexpr bool IsGpuCopyable = std::is_standard_layout_v<T> && std::is_trivially_copyable_v<T>;

	static_assert(sizeof(FrameConstants) == 16 && IsGpuCopyable<FrameConstants>);

	static_assert(sizeof(SkinMatrix) == 48 && IsGpuCopyable<SkinMatrix>);
	static_assert(offsetof(SkinMatrix, Row1) == 16 && offsetof(SkinMatrix, Row2) == 32);
	static_assert(sizeof(SkinningConstants) == 16 && IsGpuCopyable<SkinningConstants>);
	static_assert(offsetof(SkinningConstants, JointOffset) == 4 && offsetof(SkinningConstants, JointCount) == 8 && offsetof(SkinningConstants, BaseVertex) == 12);
	static_assert(offsetof(FrameConstants, DeltaTime) == 4 && offsetof(FrameConstants, FrameIndex) == 8);

	static_assert(sizeof(ViewConstants) == 848 && IsGpuCopyable<ViewConstants>);
	static_assert(offsetof(ViewConstants, Projection) == 64);
	static_assert(offsetof(ViewConstants, ViewProjection) == 128);
	static_assert(offsetof(ViewConstants, InverseView) == 192);
	static_assert(offsetof(ViewConstants, InverseProjection) == 256);
	static_assert(offsetof(ViewConstants, InverseViewProjection) == 320);
	static_assert(offsetof(ViewConstants, CameraPosition) == 384 && offsetof(ViewConstants, NearClip) == 396);
	static_assert(offsetof(ViewConstants, ViewportSize) == 400 && offsetof(ViewConstants, InvViewportSize) == 408);
	static_assert(offsetof(ViewConstants, DepthUnpack) == 416);
	static_assert(offsetof(ViewConstants, LightCount) == 432 && offsetof(ViewConstants, ShadowedDirectionalLight) == 436);
	static_assert(offsetof(ViewConstants, ViewFlags) == 440 && offsetof(ViewConstants, DebugView) == 444);
	static_assert(offsetof(ViewConstants, EnvironmentIntensity) == 448 && offsetof(ViewConstants, EnvironmentRotation) == 452);
	static_assert(offsetof(ViewConstants, PrefilteredMipCount) == 456 && offsetof(ViewConstants, SkyboxBlur) == 460);
	static_assert(offsetof(ViewConstants, AOIntensity) == 464 && offsetof(ViewConstants, ShadowDistance) == 468);
	static_assert(offsetof(ViewConstants, CascadeBlendFraction) == 472 && offsetof(ViewConstants, MaxShadowFilterTexels) == 476);
	static_assert(offsetof(ViewConstants, CascadeViewProjection) == 480);
	static_assert(offsetof(ViewConstants, CascadeSplits) == 736 && offsetof(ViewConstants, CascadeTexelWorldSize) == 752);
	static_assert(offsetof(ViewConstants, CascadeDepthRange) == 768 && offsetof(ViewConstants, ShadowMapParams) == 784);
	static_assert(offsetof(ViewConstants, FogColor) == 800 && offsetof(ViewConstants, FogDensity) == 812 && offsetof(ViewConstants, FogHeight) == 816);
	static_assert(offsetof(ViewConstants, FogHeightFalloff) == 820 && offsetof(ViewConstants, FogStartDistance) == 824);
	static_assert(offsetof(ViewConstants, FogMaxOpacity) == 828 && offsetof(ViewConstants, FogSkyOpacity) == 832);

	static_assert(sizeof(MaterialConstants) == 80 && IsGpuCopyable<MaterialConstants>);
	static_assert(offsetof(MaterialConstants, EmissiveFactor) == 16 && offsetof(MaterialConstants, AlphaCutoff) == 28);
	static_assert(offsetof(MaterialConstants, Metallic) == 32 && offsetof(MaterialConstants, OcclusionStrength) == 44);
	static_assert(offsetof(MaterialConstants, UVTransformRow0) == 48 && offsetof(MaterialConstants, UVSetMask) == 60);
	static_assert(offsetof(MaterialConstants, UVTransformRow1) == 64 && offsetof(MaterialConstants, MaterialFlags) == 76);

	static_assert(sizeof(InstanceData) == 64 && IsGpuCopyable<InstanceData>);
	static_assert(offsetof(InstanceData, WorldRow1) == 16 && offsetof(InstanceData, WorldRow2) == 32);
	static_assert(offsetof(InstanceData, PickID) == 48 && offsetof(InstanceData, Flags) == 52);
	static_assert(sizeof(DrawConstants) == 16 && sizeof(DrawConstants) <= nvrhi::c_MaxPushConstantSize && IsGpuCopyable<DrawConstants>);
	static_assert(sizeof(ShadowDrawConstants) == 80 && offsetof(ShadowDrawConstants, FirstInstance) == 64);

	static_assert(sizeof(LightData) == 64 && IsGpuCopyable<LightData>);
	static_assert(offsetof(LightData, Range) == 12 && offsetof(LightData, Color) == 16 && offsetof(LightData, TypeAndShadow) == 28);
	static_assert(offsetof(LightData, Direction) == 32 && offsetof(LightData, SpotScale) == 44 && offsetof(LightData, SpotOffset) == 48);
	static_assert(offsetof(LightData, ShadowSoftness) == 52 && offsetof(LightData, ShadowBias) == 56 && offsetof(LightData, ShadowNormalBias) == 60);
	static_assert(sizeof(ShadowData) == 96 && IsGpuCopyable<ShadowData>);
	static_assert(offsetof(ShadowData, AtlasScaleOffset) == 64 && offsetof(ShadowData, NearPlane) == 80 && offsetof(ShadowData, Layer) == 92);

	// Push constants: multiples of 4, at most 128 bytes.
	static_assert(sizeof(BloomConstants) == 32);
	static_assert(sizeof(HistogramConstants) == 16);
	static_assert(sizeof(ExposureConstants) == 48);
	static_assert(sizeof(CompositeConstants) == 16);
	static_assert(sizeof(FXAAConstants) == 24);
	static_assert(sizeof(AODepthConstants) == 48);
	static_assert(sizeof(GTAOConstants) == 64 && offsetof(GTAOConstants, SliceCount) == 48);
	static_assert(sizeof(AOFilterConstants) == 48 && offsetof(AOFilterConstants, Flags) == 32);
	static_assert(sizeof(IBLConstants) == 32);
	static_assert(sizeof(GridConstants) == 32);
	static_assert(sizeof(OverlayDrawConstants) == 32 && offsetof(OverlayDrawConstants, FirstInstance) == 16);
	static_assert(sizeof(OutlineConstants) == 48);
	static_assert(sizeof(LineDrawConstants) == 16);
	static_assert(sizeof(TextDrawConstants) == 80 && offsetof(TextDrawConstants, FirstGlyph) == 68);
	static_assert(sizeof(IconDrawConstants) == 48 && offsetof(IconDrawConstants, Icon) == 32);
	static_assert(sizeof(BlitConstants) == 16);

	// Structured-buffer elements.
	static_assert(sizeof(LineSegment) == 32 && offsetof(LineSegment, Color) == 12 && offsetof(LineSegment, End) == 16 && offsetof(LineSegment, Width) == 28);
	static_assert(sizeof(TextGlyph) == 48 && offsetof(TextGlyph, UVRect) == 16 && offsetof(TextGlyph, Color) == 32);

}
