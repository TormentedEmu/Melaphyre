#include <doctest/doctest.h>

#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/GraphicsTypes.h"
#include "Renderer/GpuTestEnvironment.h"

#include <glm/gtc/packing.hpp>

#include <array>
#include <cstring>
#include <limits>
#include <string_view>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	TextureReadback MakeReadback(nvrhi::Format format, uint32_t width, uint32_t height, size_t rowPitch, std::vector<uint8_t> pixels)
	{
		TextureReadback readback;
		readback.Width = width;
		readback.Height = height;
		readback.Format = format;
		readback.RowPitch = rowPitch;
		readback.Pixels = std::move(pixels);
		return readback;
	}

	template<typename T>
	std::vector<uint8_t> ToBytes(const std::vector<T>& values)
	{
		std::vector<uint8_t> bytes(values.size() * sizeof(T));
		std::memcpy(bytes.data(), values.data(), bytes.size());
		return bytes;
	}

	bool MayRun(std::initializer_list<std::string_view> arguments)
	{
		const std::vector<std::string_view> list(arguments);
		return MayRunGpuSuite(list);
	}

}

TEST_SUITE("Renderer")
{
	TEST_CASE("Readback: RGBA8 and BGRA8 convert to tightly packed RGBA8, dropping row padding")
	{
		// 2x2 with an 12-byte row pitch (4 bytes of padding per row).
		const TextureReadback rgba = MakeReadback(nvrhi::Format::RGBA8_UNORM, 2, 2, 12, { 1, 2, 3, 4, 5, 6, 7, 8, 0, 0, 0, 0, 9, 10, 11, 12, 13, 14, 15, 16, 0, 0, 0, 0 });
		Result<std::vector<uint8_t>> converted = rgba.ToRGBA8();
		REQUIRE(converted);
		CHECK(*converted == std::vector<uint8_t>{ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 });
		CHECK(rgba.GetPixelRGBA8(1, 1) == std::array<uint8_t, 4>{ 13, 14, 15, 16 });

		const TextureReadback bgra = MakeReadback(nvrhi::Format::SBGRA8_UNORM, 1, 1, 4, { 30, 20, 10, 255 });
		converted = bgra.ToRGBA8();
		REQUIRE(converted);
		CHECK(*converted == std::vector<uint8_t>{ 10, 20, 30, 255 });
	}

	TEST_CASE("Readback: float formats are clamped and rounded to 8 bits")
	{
		const TextureReadback floats = MakeReadback(nvrhi::Format::RGBA32_FLOAT, 1, 1, 16, ToBytes(std::vector<float>{ 0.2f, -1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN() }));
		Result<std::vector<uint8_t>> converted = floats.ToRGBA8();
		REQUIRE(converted);
		CHECK(*converted == std::vector<uint8_t>{ 51, 0, 255, 0 });
		CHECK(floats.GetPixelRGBA32F(0, 0)[0] == doctest::Approx(0.2f));

		const std::vector<uint16_t> halves = { glm::packHalf1x16(1.0f), glm::packHalf1x16(0.5f), glm::packHalf1x16(0.0f), glm::packHalf1x16(1.0f) };
		const TextureReadback half = MakeReadback(nvrhi::Format::RGBA16_FLOAT, 1, 1, 8, ToBytes(halves));
		converted = half.ToRGBA8();
		REQUIRE(converted);
		CHECK(*converted == std::vector<uint8_t>{ 255, 128, 0, 255 });
	}

	TEST_CASE("Readback: unsupported formats and short data are errors")
	{
		CHECK(MakeReadback(nvrhi::Format::R32_UINT, 1, 1, 4, { 0, 0, 0, 0 }).ToRGBA8().IsError());
		CHECK(MakeReadback(nvrhi::Format::BC1_UNORM, 4, 4, 8, std::vector<uint8_t>(8)).ToRGBA8().IsError());
		CHECK(MakeReadback(nvrhi::Format::RGBA8_UNORM, 2, 2, 8, std::vector<uint8_t>(12)).ToRGBA8().IsError());
		CHECK(MakeReadback(nvrhi::Format::RGBA8_UNORM, 2, 1, 4, std::vector<uint8_t>(8)).ToRGBA8().IsError());
	}

	TEST_CASE("Resources: descriptions carry the debug name, usage and resting state")
	{
		const nvrhi::TextureDesc texture = GraphicsResources::Texture2D("Albedo", 256, 128, nvrhi::Format::SRGBA8_UNORM, 9);
		CHECK(texture.debugName == "Albedo");
		CHECK(texture.width == 256);
		CHECK(texture.height == 128);
		CHECK(texture.mipLevels == 9);
		CHECK(texture.keepInitialState);
		CHECK(texture.initialState == nvrhi::ResourceStates::ShaderResource);
		CHECK_FALSE(texture.isRenderTarget);

		const nvrhi::TextureDesc target = GraphicsResources::RenderTarget("Viewport", 640, 360, nvrhi::Format::RGBA16_FLOAT);
		CHECK(target.isRenderTarget);
		CHECK(target.useClearValue);
		CHECK(target.initialState == nvrhi::ResourceStates::ShaderResource);

		const nvrhi::TextureDesc depth = GraphicsResources::DepthTarget("Depth", 640, 360, nvrhi::Format::D32);
		CHECK(depth.isRenderTarget);
		CHECK(depth.initialState == nvrhi::ResourceStates::DepthWrite);
		CHECK(depth.clearValue.r == 0.0f); // reversed-Z clears to 0

		const nvrhi::TextureDesc storage = GraphicsResources::StorageTexture("Output", 64, 64, nvrhi::Format::RGBA8_UNORM);
		CHECK(storage.isUAV);
		CHECK(storage.initialState == nvrhi::ResourceStates::UnorderedAccess);

		const nvrhi::BufferDesc vertices = GraphicsResources::VertexBuffer("Vertices", 1024);
		CHECK(vertices.isVertexBuffer);
		CHECK(vertices.byteSize == 1024);
		CHECK(vertices.initialState == nvrhi::ResourceStates::VertexBuffer);
		CHECK(GraphicsResources::IndexBuffer("Indices", 64).isIndexBuffer);

		const nvrhi::BufferDesc constants = GraphicsResources::VolatileConstantBuffer("Constants", 256, 16);
		CHECK(constants.isConstantBuffer);
		CHECK(constants.isVolatile);
		CHECK(constants.maxVersions == 16);

		const nvrhi::BufferDesc structured = GraphicsResources::StructuredBuffer("Lights", 48, 10, true);
		CHECK(structured.byteSize == 480);
		CHECK(structured.structStride == 48);
		CHECK(structured.canHaveUAVs);
		CHECK(structured.initialState == nvrhi::ResourceStates::UnorderedAccess);
	}

	TEST_CASE("Resources: a full mip chain ends at 1x1")
	{
		CHECK(GraphicsResources::GetMipLevelCount(1, 1) == 1);
		CHECK(GraphicsResources::GetMipLevelCount(2, 1) == 2);
		CHECK(GraphicsResources::GetMipLevelCount(5, 3) == 3);
		CHECK(GraphicsResources::GetMipLevelCount(1024, 512) == 11);
		CHECK(GraphicsResources::GetMipLevelCount(0, 0) == 1);
	}

	TEST_CASE("GPU test selection: runs that cannot include the GPU suite create no device")
	{
		CHECK(MayRun({}));
		CHECK(MayRun({ "--success" }));
		CHECK(MayRun({ "--test-suite=GPU*" }));
		CHECK(MayRun({ "-ts=gpu" }));
		CHECK(MayRun({ "--test-case=Clear*" }));
		CHECK(MayRun({ "--test-suite=Core", "--dt-test-suite=GPU" }));
		CHECK(MayRun({ "--test-suite=Core,G?U" }));

		CHECK_FALSE(MayRun({ "--test-suite-exclude=GPU*" }));
		CHECK_FALSE(MayRun({ "-tse=Scene,gpu" }));
		CHECK_FALSE(MayRun({ "--test-suite=Core" }));
		CHECK_FALSE(MayRun({ "--test-suite=GPU", "--test-suite-exclude=*" }));
		CHECK_FALSE(MayRun({ "--list-test-cases" }));
		CHECK_FALSE(MayRun({ "-ltc" }));
		CHECK_FALSE(MayRun({ "--dt-help" }));
		CHECK(MayRun({ "--list-test-cases=false" }));

		CHECK(MatchesWildcard("GPU", "*"));
		CHECK(MatchesWildcard("GPU-Window", "GPU*"));
		CHECK(MatchesWildcard("Renderer", "r*r"));
		CHECK_FALSE(MatchesWildcard("GPU", "GPU?"));
		CHECK_FALSE(MatchesWildcard("GPU", ""));
	}

	TEST_CASE("GPU test selection: only a missing GPU skips, a broken setup fails")
	{
		CHECK(IsGpuUnavailableError(GraphicsDeviceError::LoaderNotFound));
		CHECK(IsGpuUnavailableError(GraphicsDeviceError::NoVulkanDriver));
		CHECK(IsGpuUnavailableError(GraphicsDeviceError::NoSuitableDevice));
		CHECK_FALSE(IsGpuUnavailableError(GraphicsDeviceError::ValidationLayerMissing));
		CHECK_FALSE(IsGpuUnavailableError(GraphicsDeviceError::DeviceCreationFailed));
		CHECK_FALSE(IsGpuUnavailableError(GraphicsDeviceError::InstanceCreationFailed));

		const GraphicsDeviceSpecification specification = GpuTestEnvironment::GetDeviceSpecification();
		CHECK(specification.EnableValidation);
		CHECK(specification.RequireValidation);
		CHECK(specification.EnableSyncValidation);
	}

	TEST_CASE("GPU test selection: a missing validation layer skips on machines without a GPU, fails on machines with one")
	{
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::NoVulkanDriver, std::nullopt, false) == GpuAvailability::Skipped);
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::NoVulkanDriver, std::nullopt, true) == GpuAvailability::Failed);
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::DeviceCreationFailed, std::nullopt, false) == GpuAvailability::Failed);

		// GitHub's Windows runners have a Vulkan loader but no driver and no validation layer. The layer is
		// checked first, so only the attempt without it shows there is no GPU at all (the suite failed).
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::ValidationLayerMissing, GraphicsDeviceError::NoVulkanDriver, false) == GpuAvailability::Skipped);
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::ValidationLayerMissing, GraphicsDeviceError::LoaderNotFound, false) == GpuAvailability::Skipped);
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::ValidationLayerMissing, GraphicsDeviceError::NoVulkanDriver, true) == GpuAvailability::Failed);

		// A GPU without the layer is a broken setup: the tests would run unvalidated.
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::ValidationLayerMissing, GraphicsDeviceError::None, false) == GpuAvailability::Failed);
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::ValidationLayerMissing, GraphicsDeviceError::DeviceCreationFailed, false) == GpuAvailability::Failed);
		CHECK(ClassifyDeviceFailure(GraphicsDeviceError::ValidationLayerMissing, std::nullopt, false) == GpuAvailability::Failed);
	}
}
