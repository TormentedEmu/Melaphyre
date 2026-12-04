#pragma once

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <string_view>

namespace Melaphyre {

	// Descriptions of common GPU resources with the engine's conventions (Docs/Design/Renderer-RHI.md
	// §14): a debug name, automatic state tracking from a sensible resting state, and the usage flags
	// the resource needs. Pass the result to GraphicsDevice::CreateTexture/CreateBuffer.
	//
	//   nvrhi::TextureHandle target = device.CreateTexture(GraphicsResources::RenderTarget("Viewport Color", 1280, 720, nvrhi::Format::RGBA8_UNORM));
	class GraphicsResources
	{
	public:
		// A sampled texture (resting state ShaderResource) that uploads write to.
		static nvrhi::TextureDesc Texture2D(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format, uint32_t mipLevels = 1);
		// A color render target that is also sampled (resting state ShaderResource), with a black
		// clear value.
		static nvrhi::TextureDesc RenderTarget(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format);
		// A depth(-stencil) target (resting state DepthWrite), cleared to `clearDepth`.
		static nvrhi::TextureDesc DepthTarget(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format, float clearDepth = 0.0f);
		// A texture compute shaders write (resting state UnorderedAccess) and others sample.
		static nvrhi::TextureDesc StorageTexture(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format);

		static nvrhi::BufferDesc VertexBuffer(std::string_view debugName, uint64_t byteSize);
		static nvrhi::BufferDesc IndexBuffer(std::string_view debugName, uint64_t byteSize);
		// A volatile constant buffer: every write in a command list is a new version. `maxVersions`
		// must cover writes per frame x frames in flight (NVRHI reports "insufficient" otherwise).
		static nvrhi::BufferDesc VolatileConstantBuffer(std::string_view debugName, uint32_t byteSize, uint32_t maxVersions);
		// A structured buffer of `count` elements of `stride` bytes; `writable` adds UAV usage.
		static nvrhi::BufferDesc StructuredBuffer(std::string_view debugName, uint32_t stride, uint32_t count, bool writable = false);

		// The number of mip levels of a full chain down to 1x1.
		static uint32_t GetMipLevelCount(uint32_t width, uint32_t height);
	};

}
