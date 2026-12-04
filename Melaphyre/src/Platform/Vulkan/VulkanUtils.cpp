#include "mppch.h"
#include "VulkanUtils.h"

#include "Melaphyre/Core/StringUtils.h"

#include <nvrhi/vulkan.h>

namespace Melaphyre {

	namespace {

		std::optional<nvrhi::Format> ToNvrhiSwapchainFormat(VkFormat format, bool& isSrgb)
		{
			switch (format)
			{
				case VK_FORMAT_B8G8R8A8_UNORM: isSrgb = false; return nvrhi::Format::BGRA8_UNORM;
				case VK_FORMAT_R8G8B8A8_UNORM: isSrgb = false; return nvrhi::Format::RGBA8_UNORM;
				case VK_FORMAT_B8G8R8A8_SRGB: isSrgb = true; return nvrhi::Format::SBGRA8_UNORM;
				case VK_FORMAT_R8G8B8A8_SRGB: isSrgb = true; return nvrhi::Format::SRGBA8_UNORM;
				default: return std::nullopt;
			}
		}

		bool ContainsCaseInsensitive(std::string_view text, std::string_view pattern)
		{
			if (pattern.empty())
				return true;
			for (size_t start = 0; start + pattern.size() <= text.size(); start++)
			{
				if (StringUtils::EqualsIgnoreCase(text.substr(start, pattern.size()), pattern))
					return true;
			}
			return false;
		}

	}

	std::string FormatVulkanVersion(uint32_t version)
	{
		return fmt::format("{}.{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version), VK_API_VERSION_PATCH(version));
	}

	std::string_view VulkanResultToString(VkResult result)
	{
		return nvrhi::vulkan::resultToString(result);
	}

	std::string_view PresentModeToString(VkPresentModeKHR mode)
	{
		switch (mode)
		{
			case VK_PRESENT_MODE_IMMEDIATE_KHR: return "IMMEDIATE";
			case VK_PRESENT_MODE_MAILBOX_KHR: return "MAILBOX";
			case VK_PRESENT_MODE_FIFO_KHR: return "FIFO";
			case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "FIFO_RELAXED";
			default: return "other";
		}
	}

	GraphicsDeviceType ToGraphicsDeviceType(VkPhysicalDeviceType type)
	{
		switch (type)
		{
			case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return GraphicsDeviceType::IntegratedGpu;
			case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return GraphicsDeviceType::DiscreteGpu;
			case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return GraphicsDeviceType::VirtualGpu;
			case VK_PHYSICAL_DEVICE_TYPE_CPU: return GraphicsDeviceType::Cpu;
			default: return GraphicsDeviceType::Other;
		}
	}

	std::optional<SurfaceFormatChoice> ChooseSurfaceFormat(std::span<const VkSurfaceFormatKHR> available)
	{
		if (available.size() == 1 && available[0].format == VK_FORMAT_UNDEFINED)
			return SurfaceFormatChoice{ { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR }, nvrhi::Format::BGRA8_UNORM, false };

		constexpr VkFormat preference[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB };
		for (const VkFormat wanted : preference)
		{
			for (const VkSurfaceFormatKHR& candidate : available)
			{
				if (candidate.format != wanted || candidate.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
					continue;

				bool isSrgb = false;
				const std::optional<nvrhi::Format> format = ToNvrhiSwapchainFormat(candidate.format, isSrgb);
				return SurfaceFormatChoice{ candidate, *format, isSrgb };
			}
		}
		return std::nullopt;
	}

	VkPresentModeKHR ChoosePresentMode(std::span<const VkPresentModeKHR> available, bool vsync)
	{
		if (vsync)
			return VK_PRESENT_MODE_FIFO_KHR;

		for (const VkPresentModeKHR wanted : { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR })
		{
			if (std::find(available.begin(), available.end(), wanted) != available.end())
				return wanted;
		}
		return VK_PRESENT_MODE_FIFO_KHR;
	}

	VkExtent2D ChooseSwapchainExtent(const VkSurfaceCapabilitiesKHR& capabilities, glm::uvec2 framebufferSize)
	{
		if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max())
			return capabilities.currentExtent;

		if (framebufferSize.x == 0 || framebufferSize.y == 0)
			return { 0, 0 };

		VkExtent2D extent;
		extent.width = std::clamp(framebufferSize.x, capabilities.minImageExtent.width, std::max(capabilities.minImageExtent.width, capabilities.maxImageExtent.width));
		extent.height = std::clamp(framebufferSize.y, capabilities.minImageExtent.height, std::max(capabilities.minImageExtent.height, capabilities.maxImageExtent.height));
		return extent;
	}

	uint32_t ChooseSwapchainImageCount(const VkSurfaceCapabilitiesKHR& capabilities)
	{
		uint32_t count = std::max(capabilities.minImageCount + 1, 3u);
		if (capabilities.maxImageCount != 0)
			count = std::min(count, capabilities.maxImageCount);
		return count;
	}

	VkCompositeAlphaFlagBitsKHR ChooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported)
	{
		constexpr VkCompositeAlphaFlagBitsKHR preference[] = { VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR };
		for (const VkCompositeAlphaFlagBitsKHR mode : preference)
		{
			if ((supported & static_cast<VkCompositeAlphaFlagsKHR>(mode)) != 0)
				return mode;
		}
		// Every surface supports at least one mode (the spec requires it); OPAQUE is the natural guess.
		return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
	}

	std::optional<uint32_t> FindMemoryType(const VkPhysicalDeviceMemoryProperties& properties, uint32_t memoryTypeBits, VkMemoryPropertyFlags requiredFlags)
	{
		for (uint32_t index = 0; index < properties.memoryTypeCount && index < VK_MAX_MEMORY_TYPES; index++)
		{
			if ((memoryTypeBits & (1u << index)) != 0 && (properties.memoryTypes[index].propertyFlags & requiredFlags) == requiredFlags)
				return index;
		}
		return std::nullopt;
	}

	bool IsHostMemoryCoherent(const VkPhysicalDeviceMemoryProperties& properties, uint32_t memoryTypeBits)
	{
		const VkMemoryPropertyFlags write = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
		const VkMemoryPropertyFlags read = static_cast<VkMemoryPropertyFlags>(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) | static_cast<VkMemoryPropertyFlags>(VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
		for (const VkMemoryPropertyFlags flags : { write, read })
		{
			const std::optional<uint32_t> type = FindMemoryType(properties, memoryTypeBits, flags);
			if (!type || (properties.memoryTypes[*type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0)
				return false;
		}
		return true;
	}

	PhysicalDeviceEvaluation EvaluatePhysicalDevice(const PhysicalDeviceCandidate& candidate, bool windowed)
	{
		PhysicalDeviceEvaluation evaluation;
		switch (candidate.Type)
		{
			case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: evaluation.TypeScore = 1000; break;
			case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: evaluation.TypeScore = 100; break;
			case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: evaluation.TypeScore = 10; break;
			case VK_PHYSICAL_DEVICE_TYPE_CPU: evaluation.TypeScore = 1; break;
			default: evaluation.TypeScore = 0; break;
		}

		if (candidate.ApiVersion < VK_API_VERSION_1_3)
			evaluation.RejectionReason = fmt::format("supports Vulkan {}, 1.3 is required", FormatVulkanVersion(candidate.ApiVersion));
		else if (!candidate.TimelineSemaphore)
			evaluation.RejectionReason = "the timelineSemaphore feature is missing";
		else if (!candidate.Synchronization2)
			evaluation.RejectionReason = "the synchronization2 feature is missing";
		else if (!candidate.DynamicRendering)
			evaluation.RejectionReason = "the dynamicRendering feature is missing";
		else if (!candidate.HasGraphicsQueue)
			evaluation.RejectionReason = windowed ? "no graphics and compute queue family can present to the window" : "no graphics and compute queue family";
		else if (windowed && !candidate.HasSwapchainExtension)
			evaluation.RejectionReason = "VK_KHR_swapchain is not supported";
		else if (windowed && !candidate.HasSurfaceFormat)
			evaluation.RejectionReason = "the window surface offers no supported format (BGRA8/RGBA8, sRGB non-linear)";
		else if (!candidate.HostMemoryCoherent)
			evaluation.RejectionReason = "host-visible memory is not coherent; NVRHI uploads and readbacks would be unreliable";
		evaluation.Suitable = evaluation.RejectionReason.empty();
		return evaluation;
	}

	PhysicalDeviceSelection SelectPhysicalDevice(std::span<const PhysicalDeviceCandidate> candidates, bool windowed, std::string_view preferred)
	{
		const auto selectBest = [&](bool onlyPreferred) {
			std::optional<size_t> best;
			PhysicalDeviceEvaluation bestEvaluation;
			for (size_t index = 0; index < candidates.size(); index++)
			{
				const PhysicalDeviceCandidate& candidate = candidates[index];
				if (onlyPreferred && !ContainsCaseInsensitive(candidate.Name, preferred))
					continue;

				const PhysicalDeviceEvaluation evaluation = EvaluatePhysicalDevice(candidate, windowed);
				if (!evaluation.Suitable)
					continue;

				const bool better = !best || evaluation.TypeScore > bestEvaluation.TypeScore ||
					(evaluation.TypeScore == bestEvaluation.TypeScore && candidate.ApiVersion > candidates[*best].ApiVersion);
				if (better)
				{
					best = index;
					bestEvaluation = evaluation;
				}
			}
			return best;
		};

		PhysicalDeviceSelection selection;
		if (!preferred.empty())
		{
			selection.Index = selectBest(true);
			selection.PreferredMatched = selection.Index.has_value();
		}
		if (!selection.Index)
			selection.Index = selectBest(false);
		return selection;
	}

}
