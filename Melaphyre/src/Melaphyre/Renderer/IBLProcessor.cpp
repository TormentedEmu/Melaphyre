#include "mppch.h"
#include "IBLProcessor.h"

#include "Melaphyre/Asset/EnvironmentMap.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/MipGenerator.h"
#include "Melaphyre/Renderer/RendererContext.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"

#include "ShaderInterop/PassConstants.h"

#include <glm/gtc/constants.hpp>
#include <nvrhi/utils.h>

namespace Melaphyre {

	namespace {

		uint32_t FloorLog2(uint32_t value)
		{
			uint32_t result = 0;
			while (value > 1)
			{
				value >>= 1;
				result++;
			}
			return result;
		}

		// The largest power of two that is <= value (value >= 1).
		uint32_t FloorPowerOfTwo(uint32_t value)
		{
			return 1u << FloorLog2(std::max(value, 1u));
		}

	}

	IBLProcessor::IBLProcessor(RendererContext& context)
		: m_Context(context)
	{
	}

	bool IBLProcessor::Initialize()
	{
		ShaderLibrary& shaders = m_Context.GetShaders();
		m_FullscreenVS = shaders.GetShader("Fullscreen", nvrhi::ShaderType::Vertex);
		m_BRDFLutPS = shaders.GetShader("BRDFLut", nvrhi::ShaderType::Pixel);
		m_EquirectPS = shaders.GetShader("EquirectToCube", nvrhi::ShaderType::Pixel);
		m_PrefilterPS = shaders.GetShader("PrefilterEnvironment", nvrhi::ShaderType::Pixel);
		nvrhi::ShaderHandle projectCS = shaders.GetShader("SHProject", nvrhi::ShaderType::Compute);
		nvrhi::ShaderHandle reduceCS = shaders.GetShader("SHReduce", nvrhi::ShaderType::Compute);
		if (!m_FullscreenVS || !m_BRDFLutPS || !m_EquirectPS || !m_PrefilterPS || !projectCS || !reduceCS)
			return false;

		bool created = false;
		RunGpuWork(m_Context.GetDevice(), "IBLProcessor::Initialize", [&]() {
			nvrhi::IDevice* device = m_Context.GetNvrhiDevice();

			nvrhi::BindingLayoutDesc equirect;
			equirect.setVisibility(nvrhi::ShaderType::Pixel)
				.setRegisterSpaceAndDescriptorSet(0)
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))
				.addItem(nvrhi::BindingLayoutItem::Sampler(0))
				.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Interop::IBLConstants)));
			m_EquirectLayout = device->createBindingLayout(equirect);
			m_PrefilterLayout = device->createBindingLayout(equirect);

			nvrhi::BindingLayoutDesc sh;
			sh.setVisibility(nvrhi::ShaderType::Compute)
				.setRegisterSpaceAndDescriptorSet(0)
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_UAV(1))
				.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Interop::IBLConstants)));
			m_SHLayout = device->createBindingLayout(sh);

			m_EquirectSampler = device->createSampler(nvrhi::SamplerDesc()
					.setAllFilters(true)
					.setAddressU(nvrhi::SamplerAddressMode::Wrap)
					.setAddressV(nvrhi::SamplerAddressMode::Clamp)
					.setAddressW(nvrhi::SamplerAddressMode::Clamp));

			if (m_SHLayout)
			{
				m_SHProjectPipeline = device->createComputePipeline(nvrhi::ComputePipelineDesc().setComputeShader(projectCS).addBindingLayout(m_SHLayout));
				m_SHReducePipeline = device->createComputePipeline(nvrhi::ComputePipelineDesc().setComputeShader(reduceCS).addBindingLayout(m_SHLayout));
			}
			created = m_EquirectLayout && m_PrefilterLayout && m_SHLayout && m_EquirectSampler && m_SHProjectPipeline && m_SHReducePipeline;
		});
		return created;
	}

	bool IBLProcessor::DrawFullscreen(nvrhi::ICommandList* commandList, nvrhi::ITexture* target, uint32_t mipLevel, uint32_t arraySlice, nvrhi::IShader* pixelShader, nvrhi::IBindingLayout* layout, nvrhi::IBindingSet* bindings, const void* pushConstants, uint32_t pushConstantsSize)
	{
		nvrhi::IDevice* device = m_Context.GetNvrhiDevice();
		nvrhi::FramebufferHandle framebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(nvrhi::FramebufferAttachment().setTexture(target).setMipLevel(mipLevel).setArraySlice(arraySlice)));
		if (!framebuffer)
			return false;

		PipelineKey key;
		key.VertexShader = m_FullscreenVS;
		key.PixelShader = pixelShader;
		key.BindingLayouts[0] = layout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.ColorFormats[0] = target->getDesc().format;
		nvrhi::IGraphicsPipeline* pipeline = m_Context.GetPipelines().Get(key);
		if (!pipeline)
			return false;

		const nvrhi::TextureDesc& desc = target->getDesc();
		const float width = static_cast<float>(std::max(1u, desc.width >> mipLevel));
		const float height = static_cast<float>(std::max(1u, desc.height >> mipLevel));
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(framebuffer);
		if (bindings)
			state.addBindingSet(bindings);
		state.viewport.addViewportAndScissorRect(nvrhi::Viewport(width, height));
		commandList->setGraphicsState(state);
		if (pushConstants)
			commandList->setPushConstants(pushConstants, pushConstantsSize);
		commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
		return true;
	}

	bool IBLProcessor::GenerateBRDFLut(nvrhi::ICommandList* commandList, nvrhi::ITexture* target)
	{
		nvrhi::utils::ScopedMarker marker(commandList, "BRDF LUT");
		return DrawFullscreen(commandList, target, 0, 0, m_BRDFLutPS, nullptr, nullptr, nullptr, 0);
	}

	std::optional<EnvironmentLighting> IBLProcessor::Process(nvrhi::ICommandList* commandList, const EnvironmentMap& environment, std::string_view name)
	{
		MP_PROFILE_FUNCTION();

		const uint32_t width = environment.GetWidth();
		const uint32_t height = environment.GetHeight();
		const GraphicsDeviceInfo& info = m_Context.GetDevice().GetInfo();
		if (width == 0 || height == 0 || environment.GetPixels().size() < static_cast<size_t>(width) * height * 4)
		{
			MP_CORE_ERROR("Environment map '{}' has no pixels; the scene gets no image-based lighting", name);
			return std::nullopt;
		}
		if (width > info.MaxTextureDimension2D || height > info.MaxTextureDimension2D)
		{
			MP_CORE_ERROR("Environment map '{}' is {}x{}, larger than the GPU's limit of {}; reduce its size in the import settings", name, width, height, info.MaxTextureDimension2D);
			return std::nullopt;
		}

		const uint32_t cubeSize = std::clamp(FloorPowerOfTwo(environment.GetCubeSize()), 16u, std::min(MaxCubeSize, FloorPowerOfTwo(info.MaxTextureDimension2D)));
		const uint32_t radianceMips = GraphicsResources::GetMipLevelCount(cubeSize, cubeSize);
		const uint32_t prefilteredSize = std::min(PrefilteredSize, cubeSize);
		const uint32_t prefilteredMips = std::min(PrefilteredMipLevels, FloorLog2(prefilteredSize) + 1);

		GraphicsDevice& graphics = m_Context.GetDevice();
		nvrhi::TextureHandle equirect = graphics.CreateTexture(GraphicsResources::Texture2D(fmt::format("{} Equirect", name), width, height, nvrhi::Format::RGBA16_FLOAT));

		nvrhi::TextureDesc radianceDesc = GraphicsResources::RenderTarget(fmt::format("{} Radiance", name), cubeSize, cubeSize, nvrhi::Format::RGBA16_FLOAT);
		radianceDesc.setDimension(nvrhi::TextureDimension::TextureCube).setArraySize(6).setMipLevels(radianceMips);
		nvrhi::TextureHandle radiance = graphics.CreateTexture(radianceDesc);

		nvrhi::TextureDesc prefilteredDesc = GraphicsResources::RenderTarget(fmt::format("{} Prefiltered", name), prefilteredSize, prefilteredSize, nvrhi::Format::RGBA16_FLOAT);
		prefilteredDesc.setDimension(nvrhi::TextureDimension::TextureCube).setArraySize(6).setMipLevels(prefilteredMips);
		nvrhi::TextureHandle prefiltered = graphics.CreateTexture(prefilteredDesc);

		nvrhi::BufferHandle sh = graphics.CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} SH", name), sizeof(glm::vec4), 9, true));
		if (!equirect || !radiance || !prefiltered || !sh)
			return std::nullopt;

		bool processed = false;
		RunGpuWork(graphics, "IBLProcessor::Process", [&]() {
			nvrhi::IDevice* device = m_Context.GetNvrhiDevice();
			nvrhi::utils::ScopedMarker marker(commandList, "Environment Processing");

			const std::span<const uint16_t> pixels = environment.GetPixels();
			commandList->writeTexture(equirect, 0, 0, pixels.data(), static_cast<size_t>(width) * 4 * sizeof(uint16_t));

			// 1. Equirect -> radiance cube mip 0.
			nvrhi::BindingSetHandle equirectSet = device->createBindingSet(nvrhi::BindingSetDesc()
																			   .addItem(nvrhi::BindingSetItem::Texture_SRV(0, equirect))
																			   .addItem(nvrhi::BindingSetItem::Sampler(0, m_EquirectSampler))
																			   .addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(Interop::IBLConstants))),
				m_EquirectLayout);
			if (!equirectSet)
				return;
			for (uint32_t face = 0; face < 6; face++)
			{
				Interop::IBLConstants constants = {};
				constants.Face = face;
				constants.FaceSize = static_cast<float>(cubeSize);
				if (!DrawFullscreen(commandList, radiance, 0, face, m_EquirectPS, m_EquirectLayout, equirectSet, &constants, sizeof(constants)))
					return;
			}

			// 2. Radiance mips (exact box filter per face).
			if (!m_Context.GetMipGenerator().Generate(commandList, radiance))
				return;

			// 3. Prefiltered mip 0 = the radiance level of the same size (roughness 0).
			const uint32_t sourceMip = FloorLog2(cubeSize / prefilteredSize);
			for (uint32_t face = 0; face < 6; face++)
				commandList->copyTexture(prefiltered, nvrhi::TextureSlice().setArraySlice(face).setMipLevel(0), radiance, nvrhi::TextureSlice().setArraySlice(face).setMipLevel(sourceMip));

			// 4. GGX prefiltering of the remaining mips.
			nvrhi::BindingSetHandle prefilterSet = device->createBindingSet(nvrhi::BindingSetDesc()
																				.addItem(nvrhi::BindingSetItem::Texture_SRV(0, radiance, nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::TextureCube))
																				.addItem(nvrhi::BindingSetItem::Sampler(0, m_Context.GetLinearClampSampler()))
																				.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(Interop::IBLConstants))),
				m_PrefilterLayout);
			if (!prefilterSet)
				return;
			for (uint32_t mip = 1; mip < prefilteredMips; mip++)
			{
				for (uint32_t face = 0; face < 6; face++)
				{
					Interop::IBLConstants constants = {};
					constants.Face = face;
					constants.SampleCount = PrefilterSampleCount;
					constants.PerceptualRoughness = static_cast<float>(mip) / static_cast<float>(prefilteredMips - 1);
					constants.SourceTexelSolidAngle = 4.0f * glm::pi<float>() / (6.0f * static_cast<float>(cubeSize) * static_cast<float>(cubeSize));
					constants.SourceMipCount = static_cast<float>(radianceMips);
					constants.FaceSize = static_cast<float>(std::max(1u, prefilteredSize >> mip));
					if (!DrawFullscreen(commandList, prefiltered, mip, face, m_PrefilterPS, m_PrefilterLayout, prefilterSet, &constants, sizeof(constants)))
						return;
				}
			}

			// 5. SH9 of the radiance.
			if (!ComputeSH(commandList, radiance, cubeSize, sh, name))
				return;

			commandList->setPermanentTextureState(radiance, nvrhi::ResourceStates::ShaderResource);
			commandList->setPermanentTextureState(prefiltered, nvrhi::ResourceStates::ShaderResource);
			commandList->setPermanentBufferState(sh, nvrhi::ResourceStates::ShaderResource);
			processed = true;
		});
		if (!processed)
		{
			MP_CORE_ERROR("Cannot process the environment map '{}'; the scene gets no image-based lighting", name);
			return std::nullopt;
		}

		EnvironmentLighting lighting;
		lighting.Radiance = radiance;
		lighting.Prefiltered = prefiltered;
		lighting.SH = sh;
		lighting.PrefilteredMipCount = prefilteredMips;
		return lighting;
	}

	bool IBLProcessor::ComputeSH(nvrhi::ICommandList* commandList, nvrhi::ITexture* radiance, uint32_t cubeSize, nvrhi::IBuffer* coefficients, std::string_view name)
	{
		const uint32_t faceSize = std::min(SHSourceFaceSize, cubeSize);
		const uint32_t sourceMip = FloorLog2(cubeSize / faceSize);
		const uint32_t tiles = (faceSize + 7) / 8;
		const uint32_t groups = tiles * tiles * 6;

		nvrhi::BufferHandle partials = m_Context.GetDevice().CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} SH Partials", name), sizeof(glm::vec4), groups * 10, true));
		if (!partials)
			return false;

		nvrhi::BindingSetHandle bindings = m_Context.GetNvrhiDevice()->createBindingSet(nvrhi::BindingSetDesc()
																							.addItem(nvrhi::BindingSetItem::Texture_SRV(0, radiance, nvrhi::Format::UNKNOWN, nvrhi::TextureSubresourceSet(sourceMip, 1, 0, 6), nvrhi::TextureDimension::Texture2DArray))
																							.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(0, partials))
																							.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(1, coefficients))
																							.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(Interop::IBLConstants))),
			m_SHLayout);
		if (!bindings)
			return false;

		Interop::IBLConstants constants = {};
		constants.SourceFaceSize = faceSize;

		nvrhi::ComputeState project;
		project.setPipeline(m_SHProjectPipeline).addBindingSet(bindings);
		commandList->setComputeState(project);
		commandList->setPushConstants(&constants, sizeof(constants));
		commandList->dispatch(tiles, tiles, 6);

		nvrhi::ComputeState reduce;
		reduce.setPipeline(m_SHReducePipeline).addBindingSet(bindings);
		commandList->setComputeState(reduce);
		commandList->setPushConstants(&constants, sizeof(constants));
		commandList->dispatch(1, 1, 1);
		return true;
	}

}
