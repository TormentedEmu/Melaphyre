#pragma once

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <optional>
#include <string_view>

namespace Melaphyre {

	class EnvironmentMap;
	class RendererContext;

	// The image-based lighting resources of one environment map (Docs/Design/SceneRenderer.md §14.1).
	struct EnvironmentLighting
	{
		nvrhi::TextureHandle Radiance;    // RGBA16_FLOAT cube, full mip chain (the skybox)
		nvrhi::TextureHandle Prefiltered; // RGBA16_FLOAT cube, GGX-prefiltered: mip m = roughness m / (mips - 1)
		nvrhi::BufferHandle SH;           // 9 x float4: SH9 radiance coefficients (irradiance in the shader)
		uint32_t PrefilteredMipCount = 0;
	};

	// GPU precomputation for image-based lighting (§14): the split-sum BRDF lookup table (once per
	// context) and, per environment map, equirect -> cube, radiance mips, GGX prefiltering and the SH9
	// projection. Everything is recorded into a command list the caller executes. Main thread only.
	class IBLProcessor
	{
	public:
		static constexpr uint32_t PrefilteredSize = 256;
		static constexpr uint32_t PrefilteredMipLevels = 6;
		static constexpr uint32_t PrefilterSampleCount = 256;
		static constexpr uint32_t SHSourceFaceSize = 32;
		static constexpr uint32_t MaxCubeSize = 2048;

		explicit IBLProcessor(RendererContext& context);

		IBLProcessor(const IBLProcessor&) = delete;
		IBLProcessor& operator=(const IBLProcessor&) = delete;

		bool Initialize();

		// Fills the RG16_FLOAT 128x128 BRDF lookup table (a render target).
		bool GenerateBRDFLut(nvrhi::ICommandList* commandList, nvrhi::ITexture* target);
		// Records the processing of an environment; null (logged) when it cannot be processed.
		std::optional<EnvironmentLighting> Process(nvrhi::ICommandList* commandList, const EnvironmentMap& environment, std::string_view name);
	private:
		bool DrawFullscreen(nvrhi::ICommandList* commandList, nvrhi::ITexture* target, uint32_t mipLevel, uint32_t arraySlice, nvrhi::IShader* pixelShader, nvrhi::IBindingLayout* layout, nvrhi::IBindingSet* bindings, const void* pushConstants, uint32_t pushConstantsSize);
		bool ComputeSH(nvrhi::ICommandList* commandList, nvrhi::ITexture* radiance, uint32_t cubeSize, nvrhi::IBuffer* coefficients, std::string_view name);
	private:
		RendererContext& m_Context;
		nvrhi::ShaderHandle m_FullscreenVS;
		nvrhi::ShaderHandle m_BRDFLutPS;
		nvrhi::ShaderHandle m_EquirectPS;
		nvrhi::ShaderHandle m_PrefilterPS;
		nvrhi::BindingLayoutHandle m_EquirectLayout;
		nvrhi::BindingLayoutHandle m_PrefilterLayout;
		nvrhi::BindingLayoutHandle m_SHLayout;
		nvrhi::SamplerHandle m_EquirectSampler;
		nvrhi::ComputePipelineHandle m_SHProjectPipeline;
		nvrhi::ComputePipelineHandle m_SHReducePipeline;
	};

}
