#include "mppch.h"
#include "GraphicsResources.h"

namespace Melaphyre {

	nvrhi::TextureDesc GraphicsResources::Texture2D(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format, uint32_t mipLevels)
	{
		nvrhi::TextureDesc desc;
		desc.setDimension(nvrhi::TextureDimension::Texture2D)
			.setWidth(width)
			.setHeight(height)
			.setFormat(format)
			.setMipLevels(mipLevels)
			.setDebugName(std::string(debugName))
			.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
		return desc;
	}

	nvrhi::TextureDesc GraphicsResources::RenderTarget(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format)
	{
		nvrhi::TextureDesc desc = Texture2D(debugName, width, height, format);
		desc.setIsRenderTarget(true).setClearValue(nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		return desc;
	}

	nvrhi::TextureDesc GraphicsResources::DepthTarget(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format, float clearDepth)
	{
		nvrhi::TextureDesc desc = Texture2D(debugName, width, height, format);
		desc.setIsRenderTarget(true).setClearValue(nvrhi::Color(clearDepth, 0.0f, 0.0f, 0.0f)).enableAutomaticStateTracking(nvrhi::ResourceStates::DepthWrite);
		return desc;
	}

	nvrhi::TextureDesc GraphicsResources::StorageTexture(std::string_view debugName, uint32_t width, uint32_t height, nvrhi::Format format)
	{
		nvrhi::TextureDesc desc = Texture2D(debugName, width, height, format);
		desc.setIsUAV(true).enableAutomaticStateTracking(nvrhi::ResourceStates::UnorderedAccess);
		return desc;
	}

	nvrhi::BufferDesc GraphicsResources::VertexBuffer(std::string_view debugName, uint64_t byteSize)
	{
		nvrhi::BufferDesc desc;
		desc.setByteSize(byteSize).setIsVertexBuffer(true).setDebugName(std::string(debugName)).enableAutomaticStateTracking(nvrhi::ResourceStates::VertexBuffer);
		return desc;
	}

	nvrhi::BufferDesc GraphicsResources::IndexBuffer(std::string_view debugName, uint64_t byteSize)
	{
		nvrhi::BufferDesc desc;
		desc.setByteSize(byteSize).setIsIndexBuffer(true).setDebugName(std::string(debugName)).enableAutomaticStateTracking(nvrhi::ResourceStates::IndexBuffer);
		return desc;
	}

	nvrhi::BufferDesc GraphicsResources::VolatileConstantBuffer(std::string_view debugName, uint32_t byteSize, uint32_t maxVersions)
	{
		nvrhi::BufferDesc desc;
		desc.setByteSize(byteSize).setIsConstantBuffer(true).setIsVolatile(true).setMaxVersions(maxVersions).setDebugName(std::string(debugName));
		return desc;
	}

	nvrhi::BufferDesc GraphicsResources::StructuredBuffer(std::string_view debugName, uint32_t stride, uint32_t count, bool writable)
	{
		nvrhi::BufferDesc desc;
		desc.setByteSize(static_cast<uint64_t>(stride) * count)
			.setStructStride(stride)
			.setCanHaveUAVs(writable)
			.setDebugName(std::string(debugName))
			.enableAutomaticStateTracking(writable ? nvrhi::ResourceStates::UnorderedAccess : nvrhi::ResourceStates::ShaderResource);
		return desc;
	}

	uint32_t GraphicsResources::GetMipLevelCount(uint32_t width, uint32_t height)
	{
		uint32_t levels = 1;
		uint32_t size = std::max(width, height);
		while (size > 1)
		{
			size >>= 1;
			levels++;
		}
		return levels;
	}

}
