#include "mppch.h"
#include "MipGenerator.h"

#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"

#include <nvrhi/utils.h>

namespace Melaphyre {

	namespace {

		// Mirrors MipPushConstants in Mip/Downsample.hlsl.
		struct MipPushConstants
		{
			uint32_t SourceSize[2] = { 0, 0 };
			uint32_t Padding[2] = { 0, 0 };
		};
		static_assert(sizeof(MipPushConstants) == 16);

	}

	MipGenerator::MipGenerator(GraphicsDevice& device)
		: m_Device(device)
	{
		m_Ready = CreateDeviceObjects();
		if (!m_Ready)
			MP_CORE_ERROR("Cannot create the GPU resources of the mip generator");
	}

	bool MipGenerator::Generate(nvrhi::ICommandList* commandList, nvrhi::ITexture* texture)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(commandList && texture, "MipGenerator::Generate() needs a command list and a texture");

		const nvrhi::TextureDesc& desc = texture->getDesc();
		if (desc.mipLevels <= 1)
			return true;
		if (!m_Ready)
			return false;
		const nvrhi::FormatInfo& format = nvrhi::getFormatInfo(desc.format);
		if (!desc.isRenderTarget || desc.dimension == nvrhi::TextureDimension::Texture3D || desc.sampleCount != 1 || format.hasDepth || format.hasStencil || format.blockSize != 1)
		{
			MP_CORE_ERROR("Cannot generate mips for '{}': it must be a single-sample, uncompressed 2D/array/cube color render target ({})", desc.debugName, format.name);
			return false;
		}

		// Array and cube textures can only be viewed as arrays; each view still holds one slice.
		const bool arraySource = desc.dimension != nvrhi::TextureDimension::Texture2D;
		const nvrhi::TextureDimension sourceDimension = arraySource ? nvrhi::TextureDimension::Texture2DArray : nvrhi::TextureDimension::Texture2D;
		bool generated = false;
		RunGpuWork(m_Device, "MipGenerator::Generate", [&]() {
			nvrhi::IDevice* device = m_Device.GetDevice();
			nvrhi::utils::ScopedMarker marker(commandList, "Generate Mips");
			for (uint32_t slice = 0; slice < desc.arraySize; slice++)
			{
				for (uint32_t mip = 1; mip < desc.mipLevels; mip++)
				{
					// Binding sets and framebuffers per level are transient: the command list keeps them
					// alive until the GPU is done.
					const nvrhi::TextureSubresourceSet source(mip - 1, 1, slice, 1);
					nvrhi::FramebufferHandle framebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(nvrhi::FramebufferAttachment().setTexture(texture).setMipLevel(mip).setArraySlice(slice)));
					nvrhi::BindingSetDesc bindings;
					bindings.addItem(nvrhi::BindingSetItem::Texture_SRV(0, texture, nvrhi::Format::UNKNOWN, source, sourceDimension))
						.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(MipPushConstants)));
					nvrhi::BindingSetHandle bindingSet = device->createBindingSet(bindings, m_BindingLayout);
					nvrhi::IGraphicsPipeline* pipeline = framebuffer ? GetPipeline(framebuffer->getFramebufferInfo(), arraySource) : nullptr;
					if (!framebuffer || !bindingSet || !pipeline)
					{
						MP_CORE_ERROR("Cannot generate mip {} of '{}' (slice {})", mip, desc.debugName, slice);
						return;
					}

					const uint32_t width = std::max(1u, desc.width >> mip);
					const uint32_t height = std::max(1u, desc.height >> mip);
					nvrhi::GraphicsState state;
					state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(bindingSet);
					state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(width), static_cast<float>(height)));
					commandList->setGraphicsState(state);

					MipPushConstants constants;
					constants.SourceSize[0] = std::max(1u, desc.width >> (mip - 1));
					constants.SourceSize[1] = std::max(1u, desc.height >> (mip - 1));
					commandList->setPushConstants(&constants, sizeof(constants));
					commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
				}
			}
			generated = true;
		});
		return generated;
	}

	bool MipGenerator::CreateDeviceObjects()
	{
		ShaderLibrary& shaders = m_Device.GetShaderLibrary();
		m_VertexShader = shaders.GetShader("MipDownsample", nvrhi::ShaderType::Vertex);
		m_PixelShader = shaders.GetShader("MipDownsample", nvrhi::ShaderType::Pixel);
		const ShaderDefine arraySource[] = { { "MP_MIP_ARRAY", "1" } };
		m_ArrayPixelShader = shaders.GetShader("MipDownsample", nvrhi::ShaderType::Pixel, arraySource);
		if (!m_VertexShader || !m_PixelShader || !m_ArrayPixelShader)
			return false;

		RunGpuWork(m_Device, "MipGenerator", [&]() {
			nvrhi::BindingLayoutDesc layout;
			layout.setVisibility(nvrhi::ShaderType::Pixel)
				.setRegisterSpaceAndDescriptorSet(0)
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))
				.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(MipPushConstants)));
			m_BindingLayout = m_Device.GetDevice()->createBindingLayout(layout);
		});
		return m_BindingLayout != nullptr;
	}

	nvrhi::IGraphicsPipeline* MipGenerator::GetPipeline(const nvrhi::FramebufferInfo& framebufferInfo, bool arraySource)
	{
		auto& pipelines = arraySource ? m_ArrayPipelines : m_Pipelines;
		if (const auto cached = pipelines.find(framebufferInfo); cached != pipelines.end())
			return cached->second;

		nvrhi::GraphicsPipelineDesc desc;
		desc.setPrimType(nvrhi::PrimitiveType::TriangleList).setVertexShader(m_VertexShader).setPixelShader(arraySource ? m_ArrayPixelShader : m_PixelShader).addBindingLayout(m_BindingLayout);
		desc.renderState.rasterState.setCullNone();
		desc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);

		nvrhi::GraphicsPipelineHandle pipeline = m_Device.GetDevice()->createGraphicsPipeline(desc, framebufferInfo);
		if (!pipeline)
			return nullptr;
		pipelines.emplace(framebufferInfo, pipeline);
		return pipeline;
	}

}
