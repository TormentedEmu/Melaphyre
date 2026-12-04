#include <doctest/doctest.h>

#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Platform/Vulkan/VulkanDeviceManager.h"
#include "Renderer/GpuTestEnvironment.h"

#include <string>
#include <system_error>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// The number of references to `resource` (other than the caller's own).
	unsigned long CountReferences(nvrhi::IResource* resource)
	{
		const unsigned long count = resource->AddRef();
		resource->Release();
		return count - 1;
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU device: headless, validated, with the required features")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		const GraphicsDeviceInfo& info = device.GetInfo();

		CHECK_FALSE(info.DeviceName.empty());
		CHECK(info.ApiVersion >= VK_API_VERSION_1_3);
		CHECK_FALSE(info.ApiVersionText.empty());
		CHECK(info.MaxTextureDimension2D >= 4096);
		CHECK(info.HostMemoryCoherent);
		CHECK(info.ValidationEnabled);
		CHECK(info.SyncValidationEnabled);
		CHECK(info.Headless);
		CHECK((info.MaxSamplerAnisotropy > 0.0f) == info.SamplerAnisotropy);

		CHECK(GraphicsDevice::Exists());
		CHECK(&GraphicsDevice::Get() == &device);
		CHECK(device.GetDevice() != nullptr);
		CHECK(device.GetDevice()->getGraphicsAPI() == nvrhi::GraphicsAPI::VULKAN);
		CHECK(device.IsHeadless());
		CHECK_FALSE(device.HasBackBuffer());
		CHECK(device.GetBackBuffer() == nullptr);
		CHECK(device.GetBackBufferFramebuffer() == nullptr);
		CHECK(device.GetBackBufferFormat() == nvrhi::Format::UNKNOWN);
		CHECK(device.GetFramesInFlight() == 2);
		CHECK(device.GetPresentCount() == 0);
		CHECK_FALSE(device.IsLost());
	}

	TEST_CASE("GPU device: one device per process")
	{
		GpuTestScope gpu;
		GraphicsDeviceError error = GraphicsDeviceError::None;
		const Result<Scope<GraphicsDevice>> second = GraphicsDevice::Create(GpuTestEnvironment::GetDeviceSpecification(), nullptr, &error);
		CHECK(second.IsError());
		CHECK(error == GraphicsDeviceError::DeviceAlreadyExists);
		CHECK(&GraphicsDevice::Get() == &gpu.GetDevice());
	}

	TEST_CASE("GPU device: Vulkan and NVRHI validation messages are counted")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		const ValidationMessageStats before = device.GetValidationStats();

		// Through the debug-utils messenger, exactly like a validation layer report.
		device.GetDeviceManager().SubmitDebugMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT, "VUID-Melaphyre-Test", "injected by the test");
		CHECK(device.GetValidationStats().VulkanMessages == before.VulkanMessages + 1);

		// NVRHI's validation layer rejects a draw without a graphics state before it reaches Vulkan.
		nvrhi::CommandListHandle commandList = device.GetDevice()->createCommandList();
		commandList->open();
		commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
		commandList->close();
		// A closed list must be executed: NVRHI leaks the command buffer of one that never runs.
		device.ExecuteCommandList(commandList);
		device.WaitIdle();
		const ValidationMessageStats after = device.GetValidationStats();
		CHECK(after.NvrhiMessages > before.NvrhiMessages);

		const std::vector<std::string> messages = device.TakeValidationMessages();
		REQUIRE_FALSE(messages.empty());
		CHECK(messages.front().find("injected by the test") != std::string::npos);
		gpu.ExpectValidationMessages(after.GetTotal() - before.GetTotal());
	}

	TEST_CASE("GPU device: the headless frame loop advances, throttles and releases finished resources")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		const uint64_t firstFrame = device.GetFrameIndex();

		nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Frame Loop Target", 16, 16);
		REQUIRE(target);
		nvrhi::ITexture* observed = target;
		observed->AddRef();

		for (uint32_t frame = 0; frame < 10; frame++)
		{
			REQUIRE(device.BeginFrame());
			CHECK_FALSE(device.HasBackBuffer());
			if (target)
			{
				nvrhi::CommandListHandle commandList = device.GetDevice()->createCommandList();
				commandList->open();
				// NVRHI's clears do not keep their texture alive; an explicit state does (AGENTS.md).
				commandList->setTextureState(target, nvrhi::AllSubresources, nvrhi::ResourceStates::CopyDest);
				commandList->clearTextureFloat(target, nvrhi::AllSubresources, nvrhi::Color(0.2f, 0.4f, 0.6f, 1.0f));
				commandList->close();
				CHECK(device.ExecuteCommandList(commandList) != 0);
				// The command list in flight keeps the texture alive after the owner lets go.
				target = nullptr;
				CHECK(CountReferences(observed) > 1);
			}
			device.EndFrame();
		}

		CHECK(device.GetFrameIndex() == firstFrame + 10);
		// The GPU finished frame 0 long ago: the garbage collection of a later BeginFrame released it.
		CHECK(CountReferences(observed) == 1);
		CHECK(observed->Release() == 0);
	}

	TEST_CASE("GPU device: a lost device turns every call into a no-op" * doctest::timeout(60))
	{
		REQUIRE(GpuTestEnvironment::SuspendDevice());

		Result<Scope<GraphicsDevice>> created = GraphicsDevice::Create(GpuTestEnvironment::GetDeviceSpecification(), nullptr);
		REQUIRE_MESSAGE(created.IsOk(), (created ? std::string() : created.GetError()));
		Scope<GraphicsDevice> device = std::move(*created);
		nvrhi::CommandListHandle commandList = device->GetDevice()->createCommandList();

		// vulkan.hpp reports VK_ERROR_DEVICE_LOST and out-of-memory as std::system_error from NVRHI.
		const bool completed = RunGpuWork(*device, "the test", []() {
			throw std::system_error(std::make_error_code(std::errc::io_error), "simulated device loss");
		});
		CHECK_FALSE(completed);
		CHECK(device->IsLost());

		bool ran = false;
		CHECK_FALSE(RunGpuWork(*device, "the test", [&]() { ran = true; }));
		CHECK_FALSE(ran);
		CHECK_FALSE(device->BeginFrame());
		device->EndFrame();
		CHECK(device->ExecuteCommandList(commandList) == 0); // never reaches NVRHI
		CHECK_FALSE(device->CreateTexture(GraphicsResources::Texture2D("Lost Device Texture", 4, 4, nvrhi::Format::RGBA8_UNORM)));
		device->WaitIdle();
		device->CollectGarbage();
		CHECK(device->IsLost());

		commandList = nullptr;
		CHECK(GraphicsDevice::Destroy(std::move(device)).GetTotal() == 0);
		CHECK_FALSE(GraphicsDevice::Exists());

		// The shared device comes back for the next tests.
		CHECK(GpuTestEnvironment::GetDevice() != nullptr);
	}
}
