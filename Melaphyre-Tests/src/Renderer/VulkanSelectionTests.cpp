#include <doctest/doctest.h>

#include "Platform/Vulkan/VulkanUtils.h"

#include <array>
#include <vector>

using namespace Melaphyre;

namespace {

	VkSurfaceFormatKHR SurfaceFormat(VkFormat format, VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
	{
		return { format, colorSpace };
	}

	VkSurfaceCapabilitiesKHR Capabilities(uint32_t minImages, uint32_t maxImages, VkExtent2D current = { 1280, 720 })
	{
		VkSurfaceCapabilitiesKHR capabilities = {};
		capabilities.minImageCount = minImages;
		capabilities.maxImageCount = maxImages;
		capabilities.currentExtent = current;
		capabilities.minImageExtent = { 1, 1 };
		capabilities.maxImageExtent = { 4096, 4096 };
		return capabilities;
	}

	PhysicalDeviceCandidate SuitableCandidate(std::string name, VkPhysicalDeviceType type, uint32_t apiVersion = VK_API_VERSION_1_3)
	{
		PhysicalDeviceCandidate candidate;
		candidate.Name = std::move(name);
		candidate.Type = type;
		candidate.ApiVersion = apiVersion;
		candidate.TimelineSemaphore = true;
		candidate.Synchronization2 = true;
		candidate.DynamicRendering = true;
		candidate.HasGraphicsQueue = true;
		candidate.HasSwapchainExtension = true;
		candidate.HasSurfaceFormat = true;
		candidate.HostMemoryCoherent = true;
		return candidate;
	}

	VkPhysicalDeviceMemoryProperties MemoryTypes(std::initializer_list<VkMemoryPropertyFlags> types)
	{
		VkPhysicalDeviceMemoryProperties properties = {};
		for (const VkMemoryPropertyFlags flags : types)
			properties.memoryTypes[properties.memoryTypeCount++].propertyFlags = flags;
		return properties;
	}

	constexpr VkMemoryPropertyFlags DeviceLocal = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
	constexpr VkMemoryPropertyFlags HostVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
	constexpr VkMemoryPropertyFlags HostCoherent = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	constexpr VkMemoryPropertyFlags HostCached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

}

TEST_SUITE("Renderer")
{
	TEST_CASE("Vulkan: surface formats prefer UNORM BGRA8, then RGBA8, then the sRGB fallbacks")
	{
		const std::vector<VkSurfaceFormatKHR> all = { SurfaceFormat(VK_FORMAT_R8G8B8A8_SRGB), SurfaceFormat(VK_FORMAT_B8G8R8A8_SRGB), SurfaceFormat(VK_FORMAT_R8G8B8A8_UNORM), SurfaceFormat(VK_FORMAT_B8G8R8A8_UNORM) };
		std::optional<SurfaceFormatChoice> choice = ChooseSurfaceFormat(all);
		REQUIRE(choice);
		CHECK(choice->SurfaceFormat.format == VK_FORMAT_B8G8R8A8_UNORM);
		CHECK(choice->Format == nvrhi::Format::BGRA8_UNORM);
		CHECK_FALSE(choice->IsSrgb);

		const std::vector<VkSurfaceFormatKHR> rgba = { SurfaceFormat(VK_FORMAT_B8G8R8A8_SRGB), SurfaceFormat(VK_FORMAT_R8G8B8A8_UNORM) };
		choice = ChooseSurfaceFormat(rgba);
		REQUIRE(choice);
		CHECK(choice->Format == nvrhi::Format::RGBA8_UNORM);

		const std::vector<VkSurfaceFormatKHR> srgbOnly = { SurfaceFormat(VK_FORMAT_R8G8B8A8_SRGB), SurfaceFormat(VK_FORMAT_B8G8R8A8_SRGB) };
		choice = ChooseSurfaceFormat(srgbOnly);
		REQUIRE(choice);
		CHECK(choice->Format == nvrhi::Format::SBGRA8_UNORM);
		CHECK(choice->IsSrgb);
	}

	TEST_CASE("Vulkan: surface formats need the sRGB non-linear color space, UNDEFINED means anything")
	{
		const std::vector<VkSurfaceFormatKHR> wrongSpace = { SurfaceFormat(VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT), SurfaceFormat(VK_FORMAT_R16G16B16A16_SFLOAT) };
		CHECK_FALSE(ChooseSurfaceFormat(wrongSpace));
		CHECK_FALSE(ChooseSurfaceFormat({}));

		const std::vector<VkSurfaceFormatKHR> undefined = { SurfaceFormat(VK_FORMAT_UNDEFINED) };
		const std::optional<SurfaceFormatChoice> choice = ChooseSurfaceFormat(undefined);
		REQUIRE(choice);
		CHECK(choice->Format == nvrhi::Format::BGRA8_UNORM);
	}

	TEST_CASE("Vulkan: present mode follows VSync")
	{
		const std::array<VkPresentModeKHR, 4> all = { VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR };
		const std::array<VkPresentModeKHR, 2> mailbox = { VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR };
		const std::array<VkPresentModeKHR, 1> fifo = { VK_PRESENT_MODE_FIFO_KHR };

		CHECK(ChoosePresentMode(all, true) == VK_PRESENT_MODE_FIFO_KHR);
		CHECK(ChoosePresentMode(fifo, true) == VK_PRESENT_MODE_FIFO_KHR);
		CHECK(ChoosePresentMode(all, false) == VK_PRESENT_MODE_IMMEDIATE_KHR);
		CHECK(ChoosePresentMode(mailbox, false) == VK_PRESENT_MODE_MAILBOX_KHR);
		CHECK(ChoosePresentMode(fifo, false) == VK_PRESENT_MODE_FIFO_KHR);
		CHECK(ChoosePresentMode({}, false) == VK_PRESENT_MODE_FIFO_KHR);
	}

	TEST_CASE("Vulkan: swapchain extent uses the surface size, or the clamped window size when the surface follows the swapchain")
	{
		CHECK(ChooseSwapchainExtent(Capabilities(2, 8, { 800, 600 }), { 1024, 768 }).width == 800);

		// Minimized on Windows: the surface reports a zero extent.
		const VkExtent2D minimized = ChooseSwapchainExtent(Capabilities(2, 8, { 0, 0 }), { 0, 0 });
		CHECK(minimized.width == 0);
		CHECK(minimized.height == 0);

		// Wayland: 0xFFFFFFFF, the window decides.
		const VkExtent2D special = { 0xFFFFFFFFu, 0xFFFFFFFFu };
		const VkExtent2D fromWindow = ChooseSwapchainExtent(Capabilities(2, 8, special), { 1920, 1080 });
		CHECK(fromWindow.width == 1920);
		CHECK(fromWindow.height == 1080);
		const VkExtent2D clamped = ChooseSwapchainExtent(Capabilities(2, 8, special), { 9000, 2 });
		CHECK(clamped.width == 4096);
		CHECK(clamped.height == 2);
		const VkExtent2D zero = ChooseSwapchainExtent(Capabilities(2, 8, special), { 0, 600 });
		CHECK(zero.width == 0);
		CHECK(zero.height == 0);
	}

	TEST_CASE("Vulkan: swapchain image count is at least three and respects the maximum")
	{
		CHECK(ChooseSwapchainImageCount(Capabilities(1, 0)) == 3);
		CHECK(ChooseSwapchainImageCount(Capabilities(2, 0)) == 3);
		CHECK(ChooseSwapchainImageCount(Capabilities(3, 0)) == 4);
		CHECK(ChooseSwapchainImageCount(Capabilities(2, 2)) == 2);
		CHECK(ChooseSwapchainImageCount(Capabilities(3, 3)) == 3);
	}

	TEST_CASE("Vulkan: composite alpha prefers opaque, else the first supported mode")
	{
		CHECK(ChooseCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) == VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
		CHECK(ChooseCompositeAlpha(VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR | VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) == VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
		CHECK(ChooseCompositeAlpha(VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) == VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR);
	}

	TEST_CASE("Vulkan: host memory must be coherent for the types NVRHI picks")
	{
		// Typical desktop: device-local, host-visible coherent, host-visible coherent cached.
		CHECK(IsHostMemoryCoherent(MemoryTypes({ DeviceLocal, HostVisible | HostCoherent, HostVisible | HostCoherent | HostCached }), ~0u));
		// NVRHI picks the first HOST_VISIBLE type for uploads: a non-coherent one fails.
		CHECK_FALSE(IsHostMemoryCoherent(MemoryTypes({ HostVisible, HostVisible | HostCoherent | HostCached }), ~0u));
		// ...unless the buffer cannot use it.
		CHECK(IsHostMemoryCoherent(MemoryTypes({ HostVisible, HostVisible | HostCoherent | HostCached }), 0b10u));
		// Readback memory must be cached and coherent.
		CHECK_FALSE(IsHostMemoryCoherent(MemoryTypes({ HostVisible | HostCoherent, HostVisible | HostCached }), ~0u));
		CHECK_FALSE(IsHostMemoryCoherent(MemoryTypes({ DeviceLocal, HostVisible | HostCoherent }), ~0u));

		const VkPhysicalDeviceMemoryProperties properties = MemoryTypes({ DeviceLocal, HostVisible | HostCoherent });
		CHECK(FindMemoryType(properties, ~0u, HostVisible) == 1u);
		CHECK_FALSE(FindMemoryType(properties, 0b01u, HostVisible));
	}

	TEST_CASE("Vulkan: device requirements are checked in order, with a reason")
	{
		PhysicalDeviceCandidate candidate = SuitableCandidate("GPU", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
		PhysicalDeviceEvaluation evaluation = EvaluatePhysicalDevice(candidate, true);
		CHECK(evaluation.Suitable);
		CHECK(evaluation.RejectionReason.empty());
		CHECK(evaluation.TypeScore == 1000);

		candidate.ApiVersion = VK_API_VERSION_1_2;
		evaluation = EvaluatePhysicalDevice(candidate, false);
		CHECK_FALSE(evaluation.Suitable);
		CHECK(evaluation.RejectionReason.find("1.3 is required") != std::string::npos);

		candidate = SuitableCandidate("GPU", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU);
		candidate.Synchronization2 = false;
		evaluation = EvaluatePhysicalDevice(candidate, false);
		CHECK_FALSE(evaluation.Suitable);
		CHECK(evaluation.RejectionReason.find("synchronization2") != std::string::npos);
		CHECK(evaluation.TypeScore == 100);

		candidate = SuitableCandidate("GPU", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
		candidate.HasSwapchainExtension = false;
		candidate.HasSurfaceFormat = false;
		CHECK(EvaluatePhysicalDevice(candidate, false).Suitable); // headless needs no swapchain
		evaluation = EvaluatePhysicalDevice(candidate, true);
		CHECK_FALSE(evaluation.Suitable);
		CHECK(evaluation.RejectionReason.find("VK_KHR_swapchain") != std::string::npos);

		candidate = SuitableCandidate("GPU", VK_PHYSICAL_DEVICE_TYPE_CPU);
		candidate.HostMemoryCoherent = false;
		evaluation = EvaluatePhysicalDevice(candidate, false);
		CHECK_FALSE(evaluation.Suitable);
		CHECK(evaluation.RejectionReason.find("coherent") != std::string::npos);
	}

	TEST_CASE("Vulkan: device selection prefers discrete, then the higher API version, then enumeration order")
	{
		std::vector<PhysicalDeviceCandidate> candidates = {
			SuitableCandidate("llvmpipe", VK_PHYSICAL_DEVICE_TYPE_CPU),
			SuitableCandidate("Integrated", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU),
			SuitableCandidate("Discrete A", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, VK_API_VERSION_1_3),
			SuitableCandidate("Discrete B", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, VK_API_VERSION_1_4),
			SuitableCandidate("Discrete C", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, VK_API_VERSION_1_4),
		};
		PhysicalDeviceSelection selection = SelectPhysicalDevice(candidates, false, "");
		CHECK(selection.Index == 3u);
		CHECK_FALSE(selection.PreferredMatched);

		// The preferred device wins when it is suitable (case-insensitive substring)...
		selection = SelectPhysicalDevice(candidates, false, "INTEGRATED");
		CHECK(selection.Index == 1u);
		CHECK(selection.PreferredMatched);
		selection = SelectPhysicalDevice(candidates, false, "discrete");
		CHECK(selection.Index == 3u);

		// ...but not when it is unsuitable or absent.
		candidates[1].DynamicRendering = false;
		selection = SelectPhysicalDevice(candidates, false, "Integrated");
		CHECK(selection.Index == 3u);
		CHECK_FALSE(selection.PreferredMatched);

		// CPU implementations stay usable (CI).
		const std::vector<PhysicalDeviceCandidate> cpuOnly = { SuitableCandidate("lavapipe", VK_PHYSICAL_DEVICE_TYPE_CPU) };
		CHECK(SelectPhysicalDevice(cpuOnly, false, "").Index == 0u);

		std::vector<PhysicalDeviceCandidate> none = { SuitableCandidate("Old", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, VK_API_VERSION_1_1) };
		CHECK_FALSE(SelectPhysicalDevice(none, false, "").Index);
		CHECK_FALSE(SelectPhysicalDevice({}, false, "").Index);
	}

	TEST_CASE("Vulkan: versions and enumerations format for logs")
	{
		CHECK(FormatVulkanVersion(VK_MAKE_API_VERSION(0, 1, 4, 341)) == "1.4.341");
		CHECK(PresentModeToString(VK_PRESENT_MODE_MAILBOX_KHR) == "MAILBOX");
		CHECK(ToGraphicsDeviceType(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) == GraphicsDeviceType::DiscreteGpu);
		CHECK(ToGraphicsDeviceType(VK_PHYSICAL_DEVICE_TYPE_CPU) == GraphicsDeviceType::Cpu);
		CHECK(VulkanResultToString(VK_ERROR_DEVICE_LOST) == "VK_ERROR_DEVICE_LOST");
		CHECK(GraphicsDeviceErrorToString(GraphicsDeviceError::ValidationLayerMissing) == "ValidationLayerMissing");
		CHECK(GraphicsDeviceTypeToString(GraphicsDeviceType::IntegratedGpu) == "integrated GPU");
	}
}
