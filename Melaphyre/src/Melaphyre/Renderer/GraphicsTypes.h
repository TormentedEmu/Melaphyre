#pragma once

#include "Melaphyre/Core/Result.h"

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	struct GraphicsDeviceSpecification
	{
		std::string ApplicationName = "Melaphyre";
		// Vulkan validation layer + NVRHI validation wrapper (Debug builds, --vk-validation,
		// MP_VK_VALIDATION=1). Messages are logged and counted.
		bool EnableValidation = false;
		// Creation fails when the validation layer is missing (GPU tests); otherwise a warning.
		bool RequireValidation = false;
		// Synchronization validation (VK_EXT_layer_settings "validate_sync"); needs EnableValidation.
		bool EnableSyncValidation = false;
		bool VSync = true;
		uint32_t FramesInFlight = 2; // clamped to [1, 3]
		// Case-insensitive substring of the device name; the MP_VULKAN_DEVICE environment variable
		// overrides it.
		std::string PreferredDevice;
	};

	// Why GraphicsDevice::Create failed. The GPU test environment skips tests for LoaderNotFound,
	// NoVulkanDriver and NoSuitableDevice and fails for everything else.
	enum class GraphicsDeviceError
	{
		None = 0,
		LoaderNotFound,          // no Vulkan loader library (vulkan-1, libvulkan)
		NoVulkanDriver,          // no driver or no physical device, or a loader older than Vulkan 1.3
		InstanceCreationFailed,
		ValidationLayerMissing,  // validation required but VK_LAYER_KHRONOS_validation is not installed
		SurfaceCreationFailed,
		NoSuitableDevice,        // devices exist but none meets the requirements (logged per device)
		DeviceCreationFailed,
		SwapchainCreationFailed,
		DeviceAlreadyExists      // one GraphicsDevice per process (the Vulkan dispatcher is global)
	};

	std::string_view GraphicsDeviceErrorToString(GraphicsDeviceError error);

	enum class GraphicsDeviceType
	{
		Other = 0,
		IntegratedGpu,
		DiscreteGpu,
		VirtualGpu,
		Cpu
	};

	std::string_view GraphicsDeviceTypeToString(GraphicsDeviceType type);

	// What the selected device is and supports. Optional features are enabled exactly when reported.
	struct GraphicsDeviceInfo
	{
		std::string DeviceName;
		GraphicsDeviceType Type = GraphicsDeviceType::Other;
		uint32_t VendorID = 0;
		uint32_t DeviceID = 0;
		uint32_t ApiVersion = 0;     // VK_MAKE_API_VERSION encoding
		uint32_t DriverVersion = 0;  // vendor-specific encoding
		std::string ApiVersionText;  // "1.4.341"

		uint32_t MaxTextureDimension2D = 0;
		float MaxSamplerAnisotropy = 0.0f; // 0 when anisotropic filtering is not supported

		bool SamplerAnisotropy = false;
		bool FillModeNonSolid = false;   // wireframe
		bool IndependentBlend = false;
		bool DepthBiasClamp = false;
		bool ImageCubeArray = false;
		bool TextureCompressionBC = false;
		bool MultiDrawIndirect = false;
		bool DrawIndirectCount = false;
		bool SamplerFilterMinmax = false;
		bool SamplerMirrorClampToEdge = false;
		bool DescriptorIndexing = false; // the bindless feature set (not used by 1.0)
		bool ShaderDemoteToHelperInvocation = false; // HLSL discard (core in Vulkan 1.3)

		// Timestamps of the graphics queue (GPU pass timings): valid bits (0: none) and nanoseconds per tick.
		uint32_t TimestampValidBits = 0;
		float TimestampPeriod = 0.0f;
		// VK_EXT_memory_budget: the device reports how much memory the process uses (GraphicsDevice::GetMemoryUsage).
		bool MemoryBudget = false;

		bool HostMemoryCoherent = false;
		bool ValidationEnabled = false;
		bool SyncValidationEnabled = false;
		bool Headless = false;
	};

	// Device-local memory as the driver reports it (VK_EXT_memory_budget).
	struct GpuMemoryUsage
	{
		uint64_t Used = 0;   // by this process
		uint64_t Budget = 0; // what it may use before allocations start to fail or spill
	};

	// Validation messages counted since the device was created. A clean run has zero.
	struct ValidationMessageStats
	{
		uint64_t VulkanMessages = 0; // validation layer errors, validation/performance warnings
		uint64_t NvrhiMessages = 0;  // NVRHI warnings and errors (including its validation wrapper)
		// Vulkan loader warnings and errors: reports on the machine's Vulkan installation (drivers,
		// implicit layers of other software), not on the engine. Never part of GetTotal().
		uint64_t LoaderMessages = 0;

		uint64_t GetTotal() const { return VulkanMessages + NvrhiMessages; }
	};

	// The pixels of one texture subresource copied to the CPU (GraphicsDevice::ReadbackTexture).
	struct TextureReadback
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		nvrhi::Format Format = nvrhi::Format::UNKNOWN;
		size_t RowPitch = 0;         // bytes from one row to the next in Pixels
		std::vector<uint8_t> Pixels; // Height rows of RowPitch bytes

		// Converts to tightly packed RGBA8 (Width * 4 bytes per row, top row first). Supported formats:
		// RGBA8/BGRA8 (UNORM and sRGB: the stored bytes, swizzled), RGBA16_FLOAT and RGBA32_FLOAT
		// (clamped to [0, 1], rounded; no color-space conversion).
		Result<std::vector<uint8_t>> ToRGBA8() const;
		// One pixel as RGBA8 (formats as ToRGBA8()); asserts the coordinates are inside.
		std::array<uint8_t, 4> GetPixelRGBA8(uint32_t x, uint32_t y) const;
		// One pixel of an RGBA32_FLOAT readback; asserts the format and the coordinates.
		std::array<float, 4> GetPixelRGBA32F(uint32_t x, uint32_t y) const;
	};

}
