#pragma once

#include "Melaphyre/Renderer/GraphicsTypes.h"
#include "Platform/Vulkan/VulkanLoader.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Pure selection logic of the Vulkan back end (no Vulkan calls), so it is unit-tested without a GPU
// (Docs/Design/Renderer-RHI.md §6, §9).

namespace Melaphyre {

	std::string FormatVulkanVersion(uint32_t version);
	std::string_view VulkanResultToString(VkResult result);
	std::string_view PresentModeToString(VkPresentModeKHR mode);
	GraphicsDeviceType ToGraphicsDeviceType(VkPhysicalDeviceType type);

	// --- Swapchain ----------------------------------------------------------------------------------

	struct SurfaceFormatChoice
	{
		VkSurfaceFormatKHR SurfaceFormat = {};
		nvrhi::Format Format = nvrhi::Format::UNKNOWN;
		bool IsSrgb = false; // the sRGB fallback: ImGui uses its sRGB-target shader permutation
	};

	// Preference among SRGB_NONLINEAR color-space formats: BGRA8_UNORM, RGBA8_UNORM, then the sRGB
	// formats BGRA8_SRGB, RGBA8_SRGB. A single VK_FORMAT_UNDEFINED entry means "anything": BGRA8_UNORM.
	// Empty when none is available.
	std::optional<SurfaceFormatChoice> ChooseSurfaceFormat(std::span<const VkSurfaceFormatKHR> available);
	// VSync: FIFO (always supported). No VSync: IMMEDIATE, else MAILBOX, else FIFO.
	VkPresentModeKHR ChoosePresentMode(std::span<const VkPresentModeKHR> available, bool vsync);
	// The surface's current extent, or (0xFFFFFFFF: the surface follows the swapchain, Wayland) the
	// framebuffer size clamped to the allowed range. A zero extent means minimized: no swapchain.
	VkExtent2D ChooseSwapchainExtent(const VkSurfaceCapabilitiesKHR& capabilities, glm::uvec2 framebufferSize);
	// max(minImageCount + 1, 3), clamped to maxImageCount when that is not 0 (no limit).
	uint32_t ChooseSwapchainImageCount(const VkSurfaceCapabilitiesKHR& capabilities);
	// OPAQUE when supported, else the first supported mode (some compositors offer only
	// PRE_MULTIPLIED or INHERIT).
	VkCompositeAlphaFlagBitsKHR ChooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported);

	// --- Host memory (NVRHI's memory type choice, vulkan-allocator.cpp) ------------------------------

	// The first memory type allowed by `memoryTypeBits` whose flags contain `requiredFlags`.
	std::optional<uint32_t> FindMemoryType(const VkPhysicalDeviceMemoryProperties& properties, uint32_t memoryTypeBits, VkMemoryPropertyFlags requiredFlags);
	// NVRHI never flushes or invalidates upload and readback memory, so the types it picks for
	// CpuAccessMode::Write (HOST_VISIBLE) and CpuAccessMode::Read (HOST_VISIBLE | HOST_CACHED) must
	// be HOST_COHERENT.
	bool IsHostMemoryCoherent(const VkPhysicalDeviceMemoryProperties& properties, uint32_t memoryTypeBits);

	// --- Physical device selection ------------------------------------------------------------------

	// What selection needs to know about one physical device (gathered by VulkanDeviceManager).
	struct PhysicalDeviceCandidate
	{
		std::string Name;
		VkPhysicalDeviceType Type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
		uint32_t ApiVersion = 0;
		bool TimelineSemaphore = false;
		bool Synchronization2 = false;
		bool DynamicRendering = false;
		bool HasGraphicsQueue = false;      // a GRAPHICS | COMPUTE family (that can present, when windowed)
		bool HasSwapchainExtension = false; // VK_KHR_swapchain (windowed only)
		bool HasSurfaceFormat = false;      // a format ChooseSurfaceFormat() accepts (windowed only)
		bool HostMemoryCoherent = false;    // IsHostMemoryCoherent() over every memory type
	};

	struct PhysicalDeviceEvaluation
	{
		bool Suitable = false;
		std::string RejectionReason; // empty when suitable
		uint32_t TypeScore = 0;      // discrete 1000, integrated 100, virtual 10, CPU 1, other 0
	};

	PhysicalDeviceEvaluation EvaluatePhysicalDevice(const PhysicalDeviceCandidate& candidate, bool windowed);

	struct PhysicalDeviceSelection
	{
		std::optional<size_t> Index;  // empty when no device is suitable
		bool PreferredMatched = false; // a suitable device matched the preferred name
	};

	// The best suitable device: highest type score, then highest API version, then the first in
	// enumeration order. A non-empty `preferred` (case-insensitive substring of the name) picks the
	// best suitable match instead, when there is one.
	PhysicalDeviceSelection SelectPhysicalDevice(std::span<const PhysicalDeviceCandidate> candidates, bool windowed, std::string_view preferred);

}
