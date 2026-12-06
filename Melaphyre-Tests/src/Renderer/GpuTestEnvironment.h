#pragma once

#include "TestUtils.h"

#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/ShaderTable.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Melaphyre {

	// The test shaders (Renderer/Shaders/TestShaderManifest.cmake), generated at build time.
	std::span<const ShaderTableEntry> GetTestShaderTable();

}

namespace Melaphyre::Tests {

	// The doctest suite every GPU test belongs to: TEST_SUITE("GPU"). Scripts/test.py runs it as its
	// own suite and --no-gpu excludes it.
	inline constexpr std::string_view GpuSuiteName = "GPU";

	enum class GpuAvailability
	{
		NotProbed = 0, // the run cannot include GPU tests, so no device was created
		Available,
		Skipped,       // no Vulkan loader, driver or suitable device: GPU tests are excluded
		Failed         // a broken setup (for example a GPU without the validation layer): GPU tests fail
	};

	// Whether a run with these doctest arguments (argv without the program name) may include the GPU
	// suite: false when a --test-suite-exclude filter matches it, when --test-suite filters exist and
	// none matches it, or for listing/help runs. Lets runs without GPU tests skip creating a device.
	bool MayRunGpuSuite(std::span<const std::string_view> arguments);
	// Errors that mean "this machine has no usable GPU" (the GPU suite is skipped), as opposed to a
	// misconfiguration (it fails). MP_GPU_TESTS=require turns skipping into failure.
	bool IsGpuUnavailableError(GraphicsDeviceError error);
	// What a failed creation of the shared device means for the GPU suite. `withoutValidation` is the
	// result of a second attempt without the validation layer (GraphicsDeviceError::None: a device was
	// created), made when the first failed for want of the layer: the layer is checked before the
	// driver, so a machine with neither reported only the layer. No usable GPU either way skips
	// (unless `required`); a GPU without the layer is a broken setup and fails.
	GpuAvailability ClassifyDeviceFailure(GraphicsDeviceError error, std::optional<GraphicsDeviceError> withoutValidation, bool required);

	// One headless GraphicsDevice shared by every GPU test of the process (the Vulkan dispatcher
	// allows one device), with the validation layer required, synchronization validation on and
	// NVRHI's validation wrapper (Docs/Design/Renderer-RHI.md §19.2).
	class GpuTestEnvironment
	{
	public:
		static GraphicsDeviceSpecification GetDeviceSpecification();

		// Creates the shared device (called by main before the tests run).
		static GpuAvailability Initialize();
		static GpuAvailability GetAvailability();
		// The device name, or why there is none.
		static const std::string& GetStatus();

		// The shared device, created again if a test suspended it; null when unavailable.
		static GraphicsDevice* GetDevice();
		// Destroys the shared device so a test can create its own (lost-device and window tests).
		// False when the teardown reported validation messages (leaked GPU objects).
		static bool SuspendDevice();
		// Destroys the shared device after the run. False when the teardown reported validation
		// messages.
		static bool Shutdown();
	};

	// Guards one GPU test case: requires the shared device and, at the end, waits for the GPU,
	// collects garbage and checks that the test added no validation message (beyond the ones it
	// announced with ExpectValidationMessages()). Declare it first in the test, so every GPU resource
	// of the test is released before the check.
	class GpuTestScope
	{
	public:
		GpuTestScope();
		~GpuTestScope();

		GpuTestScope(const GpuTestScope&) = delete;
		GpuTestScope& operator=(const GpuTestScope&) = delete;

		GraphicsDevice& GetDevice() { return *m_Device; }
		// The test provokes `count` more validation messages on purpose.
		void ExpectValidationMessages(uint64_t count) { m_ExpectedMessages += count; }
	private:
		GraphicsDevice* m_Device = nullptr;
		uint64_t m_BaselineMessages = 0;
		uint64_t m_ExpectedMessages = 0;
	};

	// An RGBA8/BGRA8/float render target that can be read back (resting state ShaderResource).
	nvrhi::TextureHandle CreateTestRenderTarget(GraphicsDevice& device, std::string_view name, uint32_t width, uint32_t height, nvrhi::Format format = nvrhi::Format::RGBA8_UNORM);
	// Runs `record` in a fresh command list, executes it and waits for the GPU.
	template<typename Function>
	void RunCommands(GraphicsDevice& device, Function&& record)
	{
		nvrhi::CommandListHandle commandList = device.GetDevice()->createCommandList();
		commandList->open();
		record(commandList.Get());
		commandList->close();
		device.ExecuteCommandList(commandList);
		device.WaitIdle();
	}

}
