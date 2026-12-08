#pragma once

#include "Melaphyre/Renderer/RenderPassProfiling.h"
#include "Melaphyre/Renderer/SceneRenderer.h"

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstdint>
#include <vector>

// Private structures of SceneRenderer shared by its implementation files (SceneRenderer*.cpp).

namespace Melaphyre {

	inline constexpr nvrhi::Format HDRFormat = nvrhi::Format::RGBA16_FLOAT;
	inline constexpr nvrhi::Format OutputFormat = nvrhi::Format::RGBA8_UNORM;
	inline constexpr nvrhi::Format DepthFormat = nvrhi::Format::D32;
	inline constexpr nvrhi::Format NormalFormat = nvrhi::Format::RG16_FLOAT;
	inline constexpr nvrhi::Format EntityIDFormat = nvrhi::Format::R32_UINT;
	inline constexpr nvrhi::Format MaskFormat = nvrhi::Format::R8_UNORM;
	inline constexpr nvrhi::Format AOFormat = nvrhi::Format::R8_UNORM;
	inline constexpr nvrhi::Format AODepthFormat = nvrhi::Format::R32_FLOAT;
	inline constexpr uint32_t AODepthMips = 5;
	inline constexpr uint32_t MaxBloomMips = 6;
	inline constexpr uint32_t MaxShadowData = 32;
	// Pick readbacks in flight; requests beyond the free slots wait for a later frame.
	inline constexpr uint32_t PickSlotCount = 8;
	// Mesh instances and instance indices the instance buffers hold at first (they double as needed).
	inline constexpr uint32_t InitialInstanceCapacity = 1024;
	// The largest instance buffer: the storage buffer range every Vulkan device supports
	// (maxStorageBufferRange >= 2^27 bytes, and NVRHI binds whole buffers). More instances or indices than
	// fit fail the frame (2,097,152 instance records, 33,554,432 indices).
	inline constexpr size_t MaxStorageBufferBytes = size_t(1) << 27;

	// Size-dependent render targets with their framebuffers and binding sets, recreated on resize.
	struct SceneRenderer::Targets
	{
		uint64_t Generation = 0;
		uint32_t Width = 0;
		uint32_t Height = 0;

		nvrhi::TextureHandle Depth;
		nvrhi::TextureHandle Normals;
		nvrhi::TextureHandle EntityID;
		nvrhi::TextureHandle HDR;
		nvrhi::TextureHandle LDR;
		nvrhi::TextureHandle Output;
		nvrhi::TextureHandle SelectionMask;

		uint32_t AOWidth = 0;
		uint32_t AOHeight = 0;
		bool HalfResolutionAO = false;
		nvrhi::TextureHandle AODepth;
		nvrhi::TextureHandle AOTerm;
		nvrhi::TextureHandle AOPong;
		nvrhi::TextureHandle AmbientOcclusion;

		uint32_t BloomWidth = 0;
		uint32_t BloomHeight = 0;
		uint32_t BloomMips = 0;
		nvrhi::TextureHandle Bloom;

		nvrhi::FramebufferHandle PrepassFramebuffer;
		nvrhi::FramebufferHandle ForwardFramebuffer;      // HDR + depth (tested, not written)
		nvrhi::FramebufferHandle LDRFramebuffer;
		nvrhi::FramebufferHandle OutputFramebuffer;
		nvrhi::FramebufferHandle OutputDepthFramebuffer;  // Output + depth (tested, not written)
		nvrhi::FramebufferHandle MaskFramebuffer;         // SelectionMask + depth (tested, not written)
		nvrhi::FramebufferHandle EntityIDFramebuffer;
		nvrhi::FramebufferHandle EntityIDDepthFramebuffer; // EntityID + depth (tested, not written)
		std::array<nvrhi::FramebufferHandle, AODepthMips> AODepthFramebuffers;
		nvrhi::FramebufferHandle AOTermFramebuffer;
		nvrhi::FramebufferHandle AOPongFramebuffer;
		nvrhi::FramebufferHandle AmbientOcclusionFramebuffer;
		std::vector<nvrhi::FramebufferHandle> BloomFramebuffers;

		std::array<nvrhi::BindingSetHandle, AODepthMips> AODepthSets;
		nvrhi::BindingSetHandle GTAOSet;
		nvrhi::BindingSetHandle DenoiseTermSet; // AOTerm -> next target
		nvrhi::BindingSetHandle DenoisePongSet; // AOPong -> next target (also the upsample's source)
		std::vector<nvrhi::BindingSetHandle> BloomDownSets;
		std::vector<nvrhi::BindingSetHandle> BloomUpSets;
		nvrhi::BindingSetHandle HistogramSet;
		nvrhi::BindingSetHandle CompositeSet;
		nvrhi::BindingSetHandle FXAASet;
		nvrhi::BindingSetHandle OutlineSet;
		nvrhi::BindingSetHandle BlitSet;
	};

	// Shaders, pass binding layouts and compute pipelines.
	struct SceneRenderer::Pipelines
	{
		nvrhi::ShaderHandle FullscreenVS;
		nvrhi::ShaderHandle ShadowVS;
		nvrhi::ShaderHandle ShadowMaskedVS;
		nvrhi::ShaderHandle ShadowMaskedPS;
		std::array<nvrhi::ShaderHandle, 2> PrepassVS;    // [masked]
		std::array<nvrhi::ShaderHandle, 4> PrepassPS;    // [masked + 2 * pick]
		nvrhi::ShaderHandle ForwardVS;
		std::array<nvrhi::ShaderHandle, 9> ForwardPS;    // lit: [alpha mode + 3 * burley], unlit: [6 + alpha mode]
		nvrhi::ShaderHandle SkyboxVS;
		nvrhi::ShaderHandle SkyboxPS;
		nvrhi::ShaderHandle AODepthFirstPS;
		nvrhi::ShaderHandle AODepthPS;
		nvrhi::ShaderHandle GTAOPS;
		nvrhi::ShaderHandle DenoisePS;
		nvrhi::ShaderHandle UpsamplePS;
		nvrhi::ShaderHandle BloomDownFirstPS;
		nvrhi::ShaderHandle BloomDownPS;
		nvrhi::ShaderHandle BloomUpPS;
		std::array<nvrhi::ShaderHandle, 5> CompositePS; // [tonemapper]
		nvrhi::ShaderHandle FXAAPS;
		nvrhi::ShaderHandle BlitPS;
		nvrhi::ShaderHandle OverlayMeshVS;
		nvrhi::ShaderHandle SelectionMaskPS;
		nvrhi::ShaderHandle WireframePS;
		nvrhi::ShaderHandle OverlayPickVS;
		nvrhi::ShaderHandle OverlayPickPS;
		nvrhi::ShaderHandle OutlinePS;
		nvrhi::ShaderHandle GridVS;
		nvrhi::ShaderHandle GridPS;
		nvrhi::ShaderHandle LinesVS;
		nvrhi::ShaderHandle LinesPS;
		nvrhi::ShaderHandle TextVS;
		nvrhi::ShaderHandle TextWorldVS;
		nvrhi::ShaderHandle TextPS;
		nvrhi::ShaderHandle IconVS;
		nvrhi::ShaderHandle IconPS;
		nvrhi::ShaderHandle IconPickPS;

		nvrhi::BindingLayoutHandle AODepthLayout;
		nvrhi::BindingLayoutHandle GTAOLayout;
		nvrhi::BindingLayoutHandle AOFilterLayout;
		nvrhi::BindingLayoutHandle HistogramLayout;
		nvrhi::BindingLayoutHandle ExposureLayout;
		nvrhi::BindingLayoutHandle BloomLayout;
		nvrhi::BindingLayoutHandle CompositeLayout;
		nvrhi::BindingLayoutHandle FXAALayout;
		nvrhi::BindingLayoutHandle BlitLayout;
		nvrhi::BindingLayoutHandle OutlineLayout;
		nvrhi::BindingLayoutHandle OverlayMeshLayout;
		nvrhi::BindingLayoutHandle GridLayout;
		nvrhi::BindingLayoutHandle LineLayout;
		nvrhi::BindingLayoutHandle TextLayout;
		nvrhi::BindingLayoutHandle IconLayout;

		nvrhi::ComputePipelineHandle HistogramPipeline;
		nvrhi::ComputePipelineHandle ExposurePipeline;
		nvrhi::BindingSetHandle ExposureSet;
	};

	// A full-screen pass: binds `pipeline` with `bindings` into `framebuffer` and draws one triangle.
	void DrawFullscreenPass(nvrhi::ICommandList* commandList, nvrhi::IGraphicsPipeline* pipeline, nvrhi::IFramebuffer* framebuffer, nvrhi::IBindingSet* bindings, const void* pushConstants, uint32_t pushConstantsSize);
	// The viewport of a framebuffer's first attachment (mip size included).
	nvrhi::Viewport GetFramebufferViewport(nvrhi::IFramebuffer* framebuffer);
	uint32_t PackColorRGBA8(const glm::vec4& color);

}
