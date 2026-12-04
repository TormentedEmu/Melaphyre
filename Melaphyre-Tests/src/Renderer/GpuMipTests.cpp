#include <doctest/doctest.h>

#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/MipGenerator.h"
#include "Renderer/GpuTestEnvironment.h"

#include <cmath>
#include <cstring>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	struct Tap
	{
		uint32_t Texel = 0;
		float Weight = 0.0f;
	};

	// The exact box filter along one axis (Docs/Design/Renderer-RHI.md §14.7).
	std::vector<Tap> AxisTaps(uint32_t sourceSize, uint32_t destination)
	{
		if (sourceSize <= 1)
			return { { 0, 1.0f } };
		if (sourceSize % 2 == 0)
			return { { 2 * destination, 0.5f }, { 2 * destination + 1, 0.5f } };
		const uint32_t half = sourceSize / 2;
		const float size = static_cast<float>(sourceSize);
		return { { 2 * destination, static_cast<float>(half - destination) / size }, { 2 * destination + 1, static_cast<float>(half) / size }, { 2 * destination + 2, static_cast<float>(destination + 1) / size } };
	}

	// CPU reference of one mip step for RGBA32_FLOAT data.
	std::vector<float> Downsample(const std::vector<float>& source, uint32_t width, uint32_t height)
	{
		const uint32_t destinationWidth = std::max(1u, width / 2);
		const uint32_t destinationHeight = std::max(1u, height / 2);
		std::vector<float> destination(static_cast<size_t>(destinationWidth) * destinationHeight * 4, 0.0f);
		for (uint32_t y = 0; y < destinationHeight; y++)
		{
			for (uint32_t x = 0; x < destinationWidth; x++)
			{
				for (const Tap& tapY : AxisTaps(height, y))
				{
					for (const Tap& tapX : AxisTaps(width, x))
					{
						for (uint32_t channel = 0; channel < 4; channel++)
							destination[(static_cast<size_t>(y) * destinationWidth + x) * 4 + channel] += tapX.Weight * tapY.Weight * source[(static_cast<size_t>(tapY.Texel) * width + tapX.Texel) * 4 + channel];
					}
				}
			}
		}
		return destination;
	}

	std::vector<uint8_t> ToBytes(const std::vector<float>& values)
	{
		std::vector<uint8_t> bytes(values.size() * sizeof(float));
		std::memcpy(bytes.data(), values.data(), bytes.size());
		return bytes;
	}

	nvrhi::TextureDesc MipTarget(const char* name, uint32_t width, uint32_t height, nvrhi::Format format, uint32_t arraySize = 1, nvrhi::TextureDimension dimension = nvrhi::TextureDimension::Texture2D)
	{
		nvrhi::TextureDesc desc = GraphicsResources::Texture2D(name, width, height, format, GraphicsResources::GetMipLevelCount(width, height));
		desc.setIsRenderTarget(true).setArraySize(arraySize).setDimension(dimension);
		return desc;
	}

	void Generate(GraphicsDevice& device, MipGenerator& generator, nvrhi::ITexture* texture)
	{
		bool generated = false;
		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			generated = generator.Generate(commandList, texture);
		});
		REQUIRE(generated);
	}

	void CheckFloatChain(GraphicsDevice& device, MipGenerator& generator, uint32_t width, uint32_t height)
	{
		CAPTURE(width);
		CAPTURE(height);
		std::vector<float> level(static_cast<size_t>(width) * height * 4);
		for (size_t i = 0; i < level.size(); i++)
			level[i] = static_cast<float>((i * 7 + 3) % 17) / 16.0f;

		nvrhi::TextureHandle texture = device.CreateTexture(MipTarget("Float Mip Chain", width, height, nvrhi::Format::RGBA32_FLOAT));
		REQUIRE(texture);
		REQUIRE(device.UploadTexture(texture, ToBytes(level)));
		Generate(device, generator, texture);

		uint32_t levelWidth = width;
		uint32_t levelHeight = height;
		for (uint32_t mip = 1; mip < texture->getDesc().mipLevels; mip++)
		{
			CAPTURE(mip);
			level = Downsample(level, levelWidth, levelHeight);
			levelWidth = std::max(1u, levelWidth / 2);
			levelHeight = std::max(1u, levelHeight / 2);

			const std::optional<TextureReadback> readback = device.ReadbackTexture(texture, nvrhi::TextureSlice().setMipLevel(mip));
			REQUIRE(readback);
			REQUIRE(readback->Width == levelWidth);
			REQUIRE(readback->Height == levelHeight);
			for (uint32_t y = 0; y < levelHeight; y++)
			{
				for (uint32_t x = 0; x < levelWidth; x++)
				{
					const std::array<float, 4> pixel = readback->GetPixelRGBA32F(x, y);
					for (uint32_t channel = 0; channel < 4; channel++)
						REQUIRE(std::abs(pixel[channel] - level[(static_cast<size_t>(y) * levelWidth + x) * 4 + channel]) <= 1e-6f);
				}
			}
		}
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU mips: float chains match the exact box filter, for even and odd sizes")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		MipGenerator generator(device);

		CheckFloatChain(device, generator, 4, 4);
		CheckFloatChain(device, generator, 5, 3);
		CheckFloatChain(device, generator, 7, 1);
	}

	TEST_CASE("GPU mips: sRGB textures are filtered in linear space")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		MipGenerator generator(device);

		// A black and white checkerboard: its linear average 0.5 encodes to 188, not 128.
		nvrhi::TextureHandle texture = device.CreateTexture(MipTarget("sRGB Checkerboard", 2, 2, nvrhi::Format::SRGBA8_UNORM));
		REQUIRE(texture);
		REQUIRE(device.UploadTexture(texture, std::vector<uint8_t>{ 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 0, 255 }));
		Generate(device, generator, texture);

		const std::optional<TextureReadback> readback = device.ReadbackTexture(texture, nvrhi::TextureSlice().setMipLevel(1));
		REQUIRE(readback);
		const std::array<uint8_t, 4> pixel = readback->GetPixelRGBA8(0, 0);
		for (size_t channel = 0; channel < 3; channel++)
			CHECK(std::abs(static_cast<int>(pixel[channel]) - 188) <= 1);
		CHECK(pixel[3] == 255);
	}

	TEST_CASE("GPU mips: array slices and cube faces are generated independently, single-mip and unsuitable textures are handled")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		MipGenerator generator(device);

		struct LayeredCase
		{
			const char* Name;
			uint32_t Layers;
			nvrhi::TextureDimension Dimension;
		};
		for (const LayeredCase& layered : { LayeredCase{ "Mip Array", 2, nvrhi::TextureDimension::Texture2DArray }, LayeredCase{ "Mip Cube", 6, nvrhi::TextureDimension::TextureCube } })
		{
			CAPTURE(layered.Name);
			nvrhi::TextureHandle texture = device.CreateTexture(MipTarget(layered.Name, 4, 4, nvrhi::Format::RGBA8_UNORM, layered.Layers, layered.Dimension));
			REQUIRE(texture);
			for (uint32_t slice = 0; slice < layered.Layers; slice++)
				REQUIRE(device.UploadTexture(texture, std::vector<uint8_t>(4 * 4 * 4, static_cast<uint8_t>(40 + slice * 30)), 0, 0, slice));
			Generate(device, generator, texture);

			for (uint32_t slice = 0; slice < layered.Layers; slice++)
			{
				const std::optional<TextureReadback> smallest = device.ReadbackTexture(texture, nvrhi::TextureSlice().setMipLevel(2).setArraySlice(slice));
				REQUIRE(smallest);
				const uint8_t expected = static_cast<uint8_t>(40 + slice * 30);
				CHECK(smallest->GetPixelRGBA8(0, 0) == std::array<uint8_t, 4>{ expected, expected, expected, expected });
			}
		}

		nvrhi::TextureHandle single = device.CreateTexture(GraphicsResources::Texture2D("Single Mip", 4, 4, nvrhi::Format::RGBA8_UNORM));
		nvrhi::TextureHandle notTarget = device.CreateTexture(GraphicsResources::Texture2D("Not A Target", 4, 4, nvrhi::Format::RGBA8_UNORM, 3));
		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			CHECK(generator.Generate(commandList, single));      // nothing to do
			CHECK_FALSE(generator.Generate(commandList, notTarget)); // refused, logged
		});
	}
}
