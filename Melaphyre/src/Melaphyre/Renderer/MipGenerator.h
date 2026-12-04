#pragma once

#include <nvrhi/nvrhi.h>

#include <unordered_map>

namespace Melaphyre {

	class GraphicsDevice;

	// Fills a texture's mip chain from mip 0 on the GPU (Docs/Design/Renderer-RHI.md §14.7): one
	// fullscreen pass per destination level and array slice (cube faces included), each texel the
	// exact box filter of the source texels it covers (odd sizes use three weighted taps per axis).
	// sRGB textures are filtered in linear space. Works for every color format that can be rendered
	// to and sampled; the texture needs isRenderTarget. Main thread only; release before the device.
	class MipGenerator
	{
	public:
		explicit MipGenerator(GraphicsDevice& device);
		~MipGenerator() = default;

		MipGenerator(const MipGenerator&) = delete;
		MipGenerator& operator=(const MipGenerator&) = delete;

		// Records the generation of mips 1..N-1 of every array slice into an open command list. False
		// (logged) when the texture cannot be processed; a texture with one mip needs nothing.
		bool Generate(nvrhi::ICommandList* commandList, nvrhi::ITexture* texture);
	private:
		bool CreateDeviceObjects();
		// `arraySource`: the source is viewed as a one-slice array (array and cube textures).
		nvrhi::IGraphicsPipeline* GetPipeline(const nvrhi::FramebufferInfo& framebufferInfo, bool arraySource);
	private:
		GraphicsDevice& m_Device;
		nvrhi::ShaderHandle m_VertexShader;
		nvrhi::ShaderHandle m_PixelShader;
		nvrhi::ShaderHandle m_ArrayPixelShader;
		nvrhi::BindingLayoutHandle m_BindingLayout;
		std::unordered_map<nvrhi::FramebufferInfo, nvrhi::GraphicsPipelineHandle> m_Pipelines;
		std::unordered_map<nvrhi::FramebufferInfo, nvrhi::GraphicsPipelineHandle> m_ArrayPipelines;
		bool m_Ready = false;
	};

}
