#include <doctest/doctest.h>

#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"
#include "Renderer/GpuTestEnvironment.h"

#include <array>
#include <cstring>
#include <optional>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	using Pixel = std::array<uint8_t, 4>;

	std::vector<std::span<const ShaderTableEntry>> AllShaderTables()
	{
		return { GetEngineShaderTable(), GetTestShaderTable() };
	}

	// A fullscreen-style pipeline of the test shaders, built for one framebuffer.
	nvrhi::GraphicsPipelineHandle CreatePipeline(GraphicsDevice& device, ShaderLibrary& shaders, std::string_view name, nvrhi::IFramebuffer* framebuffer, nvrhi::IBindingLayout* layout, std::span<const ShaderDefine> pixelDefines = {}, bool cullBack = false)
	{
		nvrhi::GraphicsPipelineDesc desc;
		desc.setPrimType(nvrhi::PrimitiveType::TriangleList)
			.setVertexShader(shaders.GetShader(name, nvrhi::ShaderType::Vertex))
			.setPixelShader(shaders.GetShader(name, nvrhi::ShaderType::Pixel, pixelDefines));
		if (layout)
			desc.addBindingLayout(layout);
		if (cullBack)
			desc.renderState.rasterState.setCullBack().setFrontCounterClockwise(false);
		else
			desc.renderState.rasterState.setCullNone();
		desc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
		return device.GetDevice()->createGraphicsPipeline(desc, framebuffer->getFramebufferInfo());
	}

	nvrhi::GraphicsState FullState(nvrhi::IGraphicsPipeline* pipeline, nvrhi::IFramebuffer* framebuffer, nvrhi::IBindingSet* bindings = nullptr)
	{
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(framebuffer);
		state.viewport.addViewportAndScissorRect(framebuffer->getFramebufferInfo().getViewport());
		if (bindings)
			state.addBindingSet(bindings);
		return state;
	}

	TextureReadback ReadBack(GraphicsDevice& device, nvrhi::ITexture* texture, const nvrhi::TextureSlice& slice = {})
	{
		std::optional<TextureReadback> readback = device.ReadbackTexture(texture, slice);
		REQUIRE(readback);
		return std::move(*readback);
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU render: a clear reads back exactly")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();

		for (const nvrhi::Format format : { nvrhi::Format::RGBA8_UNORM, nvrhi::Format::BGRA8_UNORM })
		{
			nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Clear Target", 8, 8, format);
			REQUIRE(target);
			// k/255 values avoid rounding ties.
			RunCommands(device, [&](nvrhi::ICommandList* commandList) {
				commandList->clearTextureFloat(target, nvrhi::AllSubresources, nvrhi::Color(51.0f / 255.0f, 102.0f / 255.0f, 204.0f / 255.0f, 1.0f));
			});

			const TextureReadback readback = ReadBack(device, target);
			CHECK(readback.Width == 8);
			CHECK(readback.Height == 8);
			CHECK(readback.RowPitch == 32);
			const Result<std::vector<uint8_t>> rgba = readback.ToRGBA8();
			REQUIRE(rgba);
			for (size_t pixel = 0; pixel < 64; pixel++)
			{
				const Pixel value = { (*rgba)[pixel * 4], (*rgba)[pixel * 4 + 1], (*rgba)[pixel * 4 + 2], (*rgba)[pixel * 4 + 3] };
				REQUIRE(value == Pixel{ 51, 102, 204, 255 });
			}
		}
	}

	TEST_CASE("GPU render: NDC +Y is the top and clockwise triangles are front faces")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		ShaderLibrary shaders(device, AllShaderTables());

		nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Triangle Target", 64, 64);
		nvrhi::FramebufferHandle framebuffer = device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));
		nvrhi::BindingLayoutHandle layout = device.GetDevice()->createBindingLayout(nvrhi::BindingLayoutDesc().setVisibility(nvrhi::ShaderType::Pixel).setRegisterSpaceAndDescriptorSet(0).addItem(nvrhi::BindingLayoutItem::PushConstants(0, 16)));
		nvrhi::BindingSetHandle bindings = device.GetDevice()->createBindingSet(nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::PushConstants(0, 16)), layout);
		// Back faces culled: the triangle is only visible if clockwise means front.
		nvrhi::GraphicsPipelineHandle pipeline = CreatePipeline(device, shaders, "TestTriangle", framebuffer, layout, {}, true);
		REQUIRE(pipeline);

		const float color[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->clearTextureFloat(target, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 1.0f, 1.0f));
			commandList->setGraphicsState(FullState(pipeline, framebuffer, bindings));
			commandList->setPushConstants(color, sizeof(color));
			commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
		});

		// Corners (-1, 1), (1, 1), (-1, 0): the top-left half of the upper half.
		const TextureReadback readback = ReadBack(device, target);
		CHECK(readback.GetPixelRGBA8(4, 4) == Pixel{ 255, 0, 0, 255 });
		CHECK(readback.GetPixelRGBA8(32, 8) == Pixel{ 255, 0, 0, 255 });
		CHECK(readback.GetPixelRGBA8(32, 24) == Pixel{ 0, 0, 255, 255 });
		CHECK(readback.GetPixelRGBA8(4, 60) == Pixel{ 0, 0, 255, 255 });
		CHECK(readback.GetPixelRGBA8(60, 60) == Pixel{ 0, 0, 255, 255 });
	}

	TEST_CASE("GPU render: an uploaded texture samples back texel for texel")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		ShaderLibrary shaders(device, AllShaderTables());

		std::vector<uint8_t> texels(4 * 4 * 4);
		for (uint32_t i = 0; i < 16; i++)
		{
			texels[i * 4 + 0] = static_cast<uint8_t>(i * 16);
			texels[i * 4 + 1] = static_cast<uint8_t>(255 - i * 16);
			texels[i * 4 + 2] = static_cast<uint8_t>(i * 3);
			texels[i * 4 + 3] = 255;
		}
		nvrhi::TextureHandle texture = device.CreateTexture(GraphicsResources::Texture2D("Sampled Texture", 4, 4, nvrhi::Format::RGBA8_UNORM));
		REQUIRE(texture);
		REQUIRE(device.UploadTexture(texture, texels));

		nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Sampling Target", 4, 4);
		nvrhi::FramebufferHandle framebuffer = device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));
		nvrhi::SamplerHandle sampler = device.GetDevice()->createSampler(nvrhi::SamplerDesc().setAllFilters(false).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
		nvrhi::BindingLayoutHandle layout = device.GetDevice()->createBindingLayout(nvrhi::BindingLayoutDesc()
				.setVisibility(nvrhi::ShaderType::Pixel)
				.setRegisterSpaceAndDescriptorSet(0)
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))
				.addItem(nvrhi::BindingLayoutItem::Sampler(0)));
		nvrhi::BindingSetHandle bindings = device.GetDevice()->createBindingSet(nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::Texture_SRV(0, texture)).addItem(nvrhi::BindingSetItem::Sampler(0, sampler)), layout);
		nvrhi::GraphicsPipelineHandle pipeline = CreatePipeline(device, shaders, "TestTextured", framebuffer, layout);
		REQUIRE(pipeline);

		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->setGraphicsState(FullState(pipeline, framebuffer, bindings));
			commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
		});

		const TextureReadback readback = ReadBack(device, target);
		const Result<std::vector<uint8_t>> rgba = readback.ToRGBA8();
		REQUIRE(rgba);
		CHECK(*rgba == texels);

		// The whole texture also reads back directly.
		const Result<std::vector<uint8_t>> direct = ReadBack(device, texture).ToRGBA8();
		REQUIRE(direct);
		CHECK(*direct == texels);
	}

	TEST_CASE("GPU render: a staged region update leaves the rest of the texture untouched")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();

		nvrhi::TextureHandle texture = device.CreateTexture(GraphicsResources::Texture2D("Partially Updated", 8, 8, nvrhi::Format::RGBA8_UNORM));
		REQUIRE(texture);
		REQUIRE(device.UploadTexture(texture, std::vector<uint8_t>(8 * 8 * 4, 0)));

		nvrhi::TextureDesc stagingDesc;
		stagingDesc.setWidth(3).setHeight(2).setFormat(nvrhi::Format::RGBA8_UNORM).setDebugName("Region Staging");
		nvrhi::StagingTextureHandle staging = device.GetDevice()->createStagingTexture(stagingDesc, nvrhi::CpuAccessMode::Write);
		REQUIRE(staging);
		size_t rowPitch = 0;
		auto* mapped = static_cast<uint8_t*>(device.GetDevice()->mapStagingTexture(staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Write, &rowPitch));
		REQUIRE(mapped);
		for (uint32_t row = 0; row < 2; row++)
			std::memset(mapped + row * rowPitch, 0xFF, 3 * 4);
		device.GetDevice()->unmapStagingTexture(staging);

		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->copyTexture(texture, nvrhi::TextureSlice().setOrigin(2, 5).setWidth(3).setHeight(2), staging, nvrhi::TextureSlice());
		});

		const TextureReadback readback = ReadBack(device, texture);
		for (uint32_t y = 0; y < 8; y++)
		{
			for (uint32_t x = 0; x < 8; x++)
			{
				const bool inside = x >= 2 && x < 5 && y >= 5 && y < 7;
				const Pixel expected = inside ? Pixel{ 255, 255, 255, 255 } : Pixel{ 0, 0, 0, 0 };
				REQUIRE(readback.GetPixelRGBA8(x, y) == expected);
			}
		}

		// A region of a texture reads back on its own.
		const TextureReadback region = ReadBack(device, texture, nvrhi::TextureSlice().setOrigin(1, 4).setWidth(2).setHeight(2));
		CHECK(region.Width == 2);
		CHECK(region.GetPixelRGBA8(0, 0) == Pixel{ 0, 0, 0, 0 });
		CHECK(region.GetPixelRGBA8(1, 1) == Pixel{ 255, 255, 255, 255 });
	}

	TEST_CASE("GPU render: buffer uploads round-trip, large, small and unaligned")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();

		// Larger than 64 KiB: NVRHI copies through its upload buffers.
		std::vector<uint8_t> large(256 * 1024);
		for (size_t i = 0; i < large.size(); i++)
			large[i] = static_cast<uint8_t>((i * 7 + 3) & 0xFF);
		nvrhi::BufferHandle buffer = device.CreateBuffer(GraphicsResources::StructuredBuffer("Round Trip Buffer", 4, static_cast<uint32_t>(large.size() / 4)));
		REQUIRE(buffer);
		REQUIRE(device.UploadBuffer(buffer, large));
		std::optional<std::vector<uint8_t>> readback = device.ReadbackBuffer(buffer, 0, large.size());
		REQUIRE(readback);
		CHECK(*readback == large);

		// Up to 64 KiB: vkCmdUpdateBuffer, at an offset.
		const std::vector<uint8_t> small(1024, 0x5A);
		REQUIRE(device.UploadBuffer(buffer, small, 4096));
		readback = device.ReadbackBuffer(buffer, 4092, 1032);
		REQUIRE(readback);
		CHECK((*readback)[3] == large[4095]);
		CHECK((*readback)[4] == 0x5A);
		CHECK((*readback)[1027] == 0x5A);
		CHECK((*readback)[1028] == large[5120]);

		// Not a whole number of words: the bytes after the range must survive (NVRHI would round the
		// write up to 4 bytes).
		const std::vector<uint8_t> odd = { 1, 2, 3, 4, 5, 6 };
		REQUIRE(device.UploadBuffer(buffer, odd, 8));
		readback = device.ReadbackBuffer(buffer, 8, 8);
		REQUIRE(readback);
		CHECK(*readback == std::vector<uint8_t>{ 1, 2, 3, 4, 5, 6, large[14], large[15] });

		// Invalid requests are refused.
		CHECK_FALSE(device.UploadBuffer(buffer, small, large.size() - 10));
		CHECK_FALSE(device.ReadbackBuffer(buffer, large.size() - 4, 8));
		CHECK_FALSE(device.ReadbackBuffer(buffer, 0, 0));
	}

	TEST_CASE("GPU render: invalid texture uploads and readbacks are refused")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();

		nvrhi::TextureHandle texture = device.CreateTexture(GraphicsResources::Texture2D("Upload Checks", 4, 4, nvrhi::Format::RGBA8_UNORM, 2));
		REQUIRE(texture);
		CHECK_FALSE(device.UploadTexture(texture, std::vector<uint8_t>(4 * 4 * 4 - 1)));
		CHECK_FALSE(device.UploadTexture(texture, std::vector<uint8_t>(64), 8)); // pitch shorter than a row
		CHECK_FALSE(device.UploadTexture(texture, std::vector<uint8_t>(64), 0, 2));
		CHECK_FALSE(device.UploadTexture(texture, std::vector<uint8_t>(64), 0, 0, 1));
		CHECK(device.UploadTexture(texture, std::vector<uint8_t>(2 * 2 * 4, 9), 0, 1));
		CHECK(device.UploadTexture(texture, std::vector<uint8_t>(32 * 3 + 16, 7), 32)); // padded rows

		const TextureReadback mip = ReadBack(device, texture, nvrhi::TextureSlice().setMipLevel(1));
		CHECK(mip.Width == 2);
		CHECK(mip.GetPixelRGBA8(1, 1) == Pixel{ 9, 9, 9, 9 });
		CHECK(ReadBack(device, texture).GetPixelRGBA8(3, 3) == Pixel{ 7, 7, 7, 7 });

		CHECK_FALSE(device.ReadbackTexture(texture, nvrhi::TextureSlice().setOrigin(3, 3).setWidth(2).setHeight(2)));
		nvrhi::TextureHandle depth = device.CreateTexture(GraphicsResources::DepthTarget("Depth Readback", 4, 4, nvrhi::Format::D32));
		REQUIRE(depth);
		CHECK_FALSE(device.ReadbackTexture(depth));
	}

	TEST_CASE("GPU render: a compute shader writes a storage texture")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		ShaderLibrary shaders(device, AllShaderTables());

		nvrhi::TextureHandle output = device.CreateTexture(GraphicsResources::StorageTexture("Compute Output", 16, 12, nvrhi::Format::RGBA8_UNORM));
		REQUIRE(output);
		nvrhi::BindingLayoutHandle layout = device.GetDevice()->createBindingLayout(nvrhi::BindingLayoutDesc().setVisibility(nvrhi::ShaderType::Compute).setRegisterSpaceAndDescriptorSet(0).addItem(nvrhi::BindingLayoutItem::Texture_UAV(0)));
		nvrhi::BindingSetHandle bindings = device.GetDevice()->createBindingSet(nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::Texture_UAV(0, output)), layout);
		nvrhi::ComputePipelineHandle pipeline = device.GetDevice()->createComputePipeline(nvrhi::ComputePipelineDesc().setComputeShader(shaders.GetShader("TestFill", nvrhi::ShaderType::Compute)).addBindingLayout(layout));
		REQUIRE(pipeline);

		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->setComputeState(nvrhi::ComputeState().setPipeline(pipeline).addBindingSet(bindings));
			commandList->dispatch(2, 2, 1);
		});

		const TextureReadback readback = ReadBack(device, output);
		for (uint32_t y = 0; y < 12; y++)
		{
			for (uint32_t x = 0; x < 16; x++)
				REQUIRE(readback.GetPixelRGBA8(x, y) == Pixel{ static_cast<uint8_t>(x), static_cast<uint8_t>(y), 51, 255 });
		}
	}

	TEST_CASE("GPU render: volatile constant buffers sized for the frames in flight raise no error")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		ShaderLibrary shaders(device, AllShaderTables());

		constexpr uint32_t WritesPerFrame = 4;
		nvrhi::BufferHandle constants = device.CreateBuffer(GraphicsResources::VolatileConstantBuffer("Color Constants", 16, WritesPerFrame * device.GetFramesInFlight()));
		nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Constant Target", 8, 8);
		nvrhi::FramebufferHandle framebuffer = device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));
		nvrhi::BindingLayoutHandle layout = device.GetDevice()->createBindingLayout(nvrhi::BindingLayoutDesc().setVisibility(nvrhi::ShaderType::Pixel).setRegisterSpaceAndDescriptorSet(0).addItem(nvrhi::BindingLayoutItem::VolatileConstantBuffer(0)));
		nvrhi::BindingSetHandle bindings = device.GetDevice()->createBindingSet(nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::ConstantBuffer(0, constants)), layout);
		nvrhi::GraphicsPipelineHandle pipeline = CreatePipeline(device, shaders, "TestConstantColor", framebuffer, layout);
		REQUIRE(pipeline);
		nvrhi::CommandListHandle commandList = device.GetDevice()->createCommandList();

		float last[4] = {};
		for (uint32_t frame = 0; frame <= device.GetFramesInFlight(); frame++)
		{
			REQUIRE(device.BeginFrame());
			commandList->open();
			for (uint32_t write = 0; write < WritesPerFrame; write++)
			{
				const float color[4] = { static_cast<float>(frame * WritesPerFrame + write) / 255.0f, 0.0f, 1.0f, 1.0f };
				std::memcpy(last, color, sizeof(color));
				commandList->writeBuffer(constants, color, sizeof(color));
				commandList->setGraphicsState(FullState(pipeline, framebuffer, bindings));
				commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
			}
			commandList->close();
			device.ExecuteCommandList(commandList);
			device.EndFrame();
		}
		device.WaitIdle();

		CHECK(ReadBack(device, target).GetPixelRGBA8(4, 4) == Pixel{ static_cast<uint8_t>(last[0] * 255.0f + 0.5f), 0, 255, 255 });
	}

	TEST_CASE("GPU render: offscreen targets are recreated at a new size")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();

		nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Resizable Target", 32, 32);
		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->clearTextureFloat(target, nvrhi::AllSubresources, nvrhi::Color(1.0f, 0.0f, 0.0f, 1.0f));
		});
		CHECK(ReadBack(device, target).GetPixelRGBA8(31, 31) == Pixel{ 255, 0, 0, 255 });

		// What a viewport does on resize: drop the old target, create one at the new size.
		nvrhi::ITexture* old = target;
		old->AddRef();
		target = CreateTestRenderTarget(device, "Resizable Target", 48, 16);
		REQUIRE(target);
		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->clearTextureFloat(target, nvrhi::AllSubresources, nvrhi::Color(0.0f, 1.0f, 0.0f, 1.0f));
		});
		const TextureReadback resized = ReadBack(device, target);
		CHECK(resized.Width == 48);
		CHECK(resized.Height == 16);
		CHECK(resized.GetPixelRGBA8(47, 15) == Pixel{ 0, 255, 0, 255 });

		device.CollectGarbage();
		CHECK(old->Release() == 0); // nothing else kept the old target alive
	}

	TEST_CASE("GPU render: shader permutations and the shader library")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		ShaderLibrary shaders(device, AllShaderTables());

		// Every embedded shader becomes a shader module (the validation layer checks the SPIR-V).
		for (const ShaderTableEntry* entry : shaders.GetEntries())
		{
			std::vector<ShaderDefine> defines;
			std::string_view key = entry->PermutationKey;
			while (!key.empty())
			{
				const size_t comma = key.find(',');
				const std::string_view pair = key.substr(0, comma);
				const size_t equals = pair.find('=');
				defines.push_back({ pair.substr(0, equals), pair.substr(equals + 1) });
				key = comma == std::string_view::npos ? std::string_view() : key.substr(comma + 1);
			}
			CHECK_MESSAGE(shaders.GetShader(entry->Name, entry->Stage, defines), entry->Name);
		}
		CHECK(shaders.GetShader("ImGui", nvrhi::ShaderType::Vertex) == shaders.GetShader("ImGui", nvrhi::ShaderType::Vertex));
		CHECK_FALSE(shaders.GetShader("Missing", nvrhi::ShaderType::Pixel));
		const ShaderDefine undeclared[] = { { "MP_TEST_RED", "2" } };
		CHECK_FALSE(shaders.GetShader("TestPermutation", nvrhi::ShaderType::Pixel, undeclared));
		CHECK(shaders.FindEntry("TestPermutation", nvrhi::ShaderType::Pixel, "MP_TEST_GREEN=51,MP_TEST_RED=1") != nullptr);
		CHECK(device.GetShaderLibrary().FindEntry("ImGui", nvrhi::ShaderType::Pixel, "MP_IMGUI_SRGB_TARGET=1") != nullptr);

		nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Permutation Target", 4, 4);
		nvrhi::FramebufferHandle framebuffer = device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));
		const ShaderDefine variant[] = { { "MP_TEST_RED" }, { "MP_TEST_GREEN", "51" } };
		nvrhi::GraphicsPipelineHandle plain = CreatePipeline(device, shaders, "TestPermutation", framebuffer, nullptr);
		nvrhi::GraphicsPipelineHandle colored = CreatePipeline(device, shaders, "TestPermutation", framebuffer, nullptr, variant);
		REQUIRE(plain);
		REQUIRE(colored);

		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->setGraphicsState(FullState(plain, framebuffer));
			commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
		});
		CHECK(ReadBack(device, target).GetPixelRGBA8(1, 1) == Pixel{ 0, 0, 0, 255 });
		RunCommands(device, [&](nvrhi::ICommandList* commandList) {
			commandList->setGraphicsState(FullState(colored, framebuffer));
			commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
		});
		CHECK(ReadBack(device, target).GetPixelRGBA8(1, 1) == Pixel{ 255, 51, 0, 255 });

		shaders.Clear();
	}
}
