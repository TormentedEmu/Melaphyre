#include "mppch.h"
#include "VulkanSwapchain.h"

#include "Melaphyre/Core/Window.h"
#include "Platform/Vulkan/VulkanDeviceManager.h"
#include "Platform/Vulkan/VulkanUtils.h"

#include <nvrhi/vulkan.h>
#include <vulkan/vulkan.hpp>

// glfwCreateWindowSurface() and glfwGetRequiredInstanceExtensions() are declared only after vulkan.h.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

namespace Melaphyre {

	namespace {

		// FIFO presentation can block while a window is occluded (Wayland); a timeout keeps the main
		// loop (and remote control) responsive.
		constexpr uint64_t AcquireTimeoutNanoseconds = 1'000'000'000;
		constexpr uint32_t AcquireTimeoutLogInterval = 60;

		VkSemaphore CreateBinarySemaphore(VkDevice device)
		{
			VkSemaphoreCreateInfo info = {};
			info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
			VkSemaphore semaphore = VK_NULL_HANDLE;
			if (VULKAN_HPP_DEFAULT_DISPATCHER.vkCreateSemaphore(device, &info, nullptr, &semaphore) != VK_SUCCESS)
				return VK_NULL_HANDLE;
			return semaphore;
		}

		void DestroySemaphoreList(VkDevice device, std::vector<VkSemaphore>& semaphores)
		{
			for (VkSemaphore semaphore : semaphores)
			{
				if (semaphore != VK_NULL_HANDLE)
					VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroySemaphore(device, semaphore, nullptr);
			}
			semaphores.clear();
		}

	}

	Result<std::vector<const char*>> VulkanSwapchain::GetRequiredInstanceExtensions()
	{
		uint32_t count = 0;
		const char** extensions = glfwGetRequiredInstanceExtensions(&count);
		if (!extensions || count == 0)
			return Error("GLFW reports no Vulkan surface support for this window system");
		return std::vector<const char*>(extensions, extensions + count);
	}

	VulkanSwapchain::VulkanSwapchain(VulkanDeviceManager& deviceManager, Window& window, bool vsync, uint32_t framesInFlight)
		: m_DeviceManager(deviceManager), m_Window(window), m_VSync(vsync), m_FramesInFlight(framesInFlight)
	{
	}

	VulkanSwapchain::~VulkanSwapchain()
	{
		ReleaseNvrhiResources();

		if (m_DeviceManager.GetVkDevice() != VK_NULL_HANDLE)
		{
			DestroySwapchain(m_Swapchain);
			m_Swapchain = VK_NULL_HANDLE;
			DestroySemaphores();
		}
		if (m_Surface != VK_NULL_HANDLE)
			VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroySurfaceKHR(m_DeviceManager.GetInstance(), m_Surface, nullptr);
	}

	Result<void> VulkanSwapchain::CreateSurface()
	{
		auto* window = static_cast<GLFWwindow*>(m_Window.GetNativeWindow());
		const VkResult result = glfwCreateWindowSurface(m_DeviceManager.GetInstance(), window, nullptr, &m_Surface);
		if (result != VK_SUCCESS)
		{
			m_Surface = VK_NULL_HANDLE;
			return Error("cannot create a Vulkan surface for the window '{}': {}", m_Window.GetTitle(), VulkanResultToString(result));
		}
		return {};
	}

	Result<void> VulkanSwapchain::Initialize()
	{
		MP_PROFILE_FUNCTION();

		m_PresentCommandList = m_DeviceManager.GetNvrhiDevice()->createCommandList();
		if (!m_PresentCommandList)
			return Error("cannot create the swapchain's command list");
		if (Result<void> created = CreateSemaphores(); !created)
			return created;
		return CreateSwapchain();
	}

	void VulkanSwapchain::ReleaseNvrhiResources()
	{
		ReleaseImages();
		m_PresentCommandList = nullptr;
	}

	SwapchainStatus VulkanSwapchain::Acquire(uint32_t slot)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(slot < m_AcquireSemaphores.size(), "Frame slot {} out of range", slot);

		m_ImageAcquired = false;
		m_ImageRequested = false;

		if (m_SurfaceLost && !RecreateSurface())
			return SwapchainStatus::NoImage;

		// The window's size is the source of truth: resize events may lag behind it.
		if (m_OutOfDate || m_Window.GetFramebufferSize() != m_CreatedFramebufferSize)
		{
			if (Result<void> recreated = Recreate(); !recreated)
				MP_CORE_ERROR("Cannot recreate the swapchain: {}", recreated.GetError());
		}
		if (m_Swapchain == VK_NULL_HANDLE)
			return SwapchainStatus::NoImage;

		const auto& vkd = VULKAN_HPP_DEFAULT_DISPATCHER;
		const VkResult result = vkd.vkAcquireNextImageKHR(m_DeviceManager.GetVkDevice(), m_Swapchain, AcquireTimeoutNanoseconds, m_AcquireSemaphores[slot], VK_NULL_HANDLE, &m_ImageIndex);
		switch (result)
		{
			case VK_SUCCESS:
				m_AcquireTimeouts = 0;
				break;
			case VK_SUBOPTIMAL_KHR:
				// The image is acquired: render and present it, recreate afterwards.
				m_OutOfDate = true;
				break;
			case VK_ERROR_OUT_OF_DATE_KHR:
				// The semaphore was not touched; retry with a new swapchain next frame.
				m_OutOfDate = true;
				return SwapchainStatus::NoImage;
			case VK_TIMEOUT:
			case VK_NOT_READY:
				LogAcquireTimeout();
				return SwapchainStatus::NoImage;
			case VK_ERROR_SURFACE_LOST_KHR:
				MP_CORE_WARN("The window surface was lost; recreating it");
				m_SurfaceLost = true;
				return SwapchainStatus::NoImage;
			default:
				MP_CORE_CRITICAL("vkAcquireNextImageKHR failed: {}", VulkanResultToString(result));
				return SwapchainStatus::DeviceLost;
		}

		// Consumed by the next submission to the graphics queue (whichever command list runs first this
		// frame). The value is ignored for binary semaphores.
		m_DeviceManager.GetNvrhiVulkanDevice()->queueWaitForSemaphore(nvrhi::CommandQueue::Graphics, m_AcquireSemaphores[slot], 0);
		m_ImageAcquired = true;
		return SwapchainStatus::Ok;
	}

	SwapchainStatus VulkanSwapchain::Present()
	{
		MP_PROFILE_FUNCTION();

		if (!m_ImageAcquired)
			return SwapchainStatus::NoImage;
		m_ImageAcquired = false;

		nvrhi::ITexture* image = m_Images[m_ImageIndex];
		m_DeviceManager.GetNvrhiVulkanDevice()->queueSignalSemaphore(nvrhi::CommandQueue::Graphics, m_PresentSemaphores[m_ImageIndex], 0);

		// Carries the present semaphore and guarantees the present layout. When nothing used the back
		// buffer this frame, it is cleared: defined content, and the batch that may consume the
		// acquire wait is never empty.
		m_PresentCommandList->open();
		if (!m_ImageRequested)
			m_PresentCommandList->clearTextureFloat(image, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		m_PresentCommandList->setTextureState(image, nvrhi::AllSubresources, nvrhi::ResourceStates::Present);
		m_PresentCommandList->commitBarriers();
		m_PresentCommandList->close();
		m_DeviceManager.GetNvrhiDevice()->executeCommandList(m_PresentCommandList);

		VkPresentInfoKHR presentInfo = {};
		presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
		presentInfo.waitSemaphoreCount = 1;
		presentInfo.pWaitSemaphores = &m_PresentSemaphores[m_ImageIndex];
		presentInfo.swapchainCount = 1;
		presentInfo.pSwapchains = &m_Swapchain;
		presentInfo.pImageIndices = &m_ImageIndex;
		const VkResult result = VULKAN_HPP_DEFAULT_DISPATCHER.vkQueuePresentKHR(m_DeviceManager.GetGraphicsQueue(), &presentInfo);
		switch (result)
		{
			case VK_SUCCESS:
				m_PresentCount++;
				return SwapchainStatus::Ok;
			case VK_SUBOPTIMAL_KHR:
			case VK_ERROR_OUT_OF_DATE_KHR:
				// The semaphore wait still happens (the spec guarantees it); recreate at the next acquire.
				m_OutOfDate = true;
				m_PresentCount += result == VK_SUBOPTIMAL_KHR ? 1 : 0;
				return SwapchainStatus::Ok;
			case VK_ERROR_SURFACE_LOST_KHR:
				MP_CORE_WARN("The window surface was lost while presenting; recreating it");
				m_SurfaceLost = true;
				return SwapchainStatus::NoImage;
			default:
				MP_CORE_CRITICAL("vkQueuePresentKHR failed: {}", VulkanResultToString(result));
				return SwapchainStatus::DeviceLost;
		}
	}

	void VulkanSwapchain::SetVSync(bool vsync)
	{
		if (vsync == m_VSync)
			return;
		m_VSync = vsync;
		m_OutOfDate = true;
	}

	nvrhi::ITexture* VulkanSwapchain::GetCurrentImage()
	{
		if (!m_ImageAcquired)
			return nullptr;
		m_ImageRequested = true;
		return m_Images[m_ImageIndex];
	}

	nvrhi::IFramebuffer* VulkanSwapchain::GetCurrentFramebuffer()
	{
		if (!m_ImageAcquired)
			return nullptr;
		m_ImageRequested = true;
		return m_Framebuffers[m_ImageIndex];
	}

	bool VulkanSwapchain::IsSwapchainImage(const nvrhi::ITexture* texture) const
	{
		return std::any_of(m_Images.begin(), m_Images.end(), [&](const nvrhi::TextureHandle& image) { return image.Get() == texture; });
	}

	Result<void> VulkanSwapchain::Recreate()
	{
		MP_PROFILE_FUNCTION();

		// Nothing may use the images, the semaphores or the old swapchain any more.
		nvrhi::IDevice* device = m_DeviceManager.GetNvrhiDevice();
		device->waitForIdle();
		ReleaseImages();
		device->runGarbageCollection();

		// After the wait no acquire semaphore is pending; fresh ones are unsignaled whatever happened
		// to the previous frames.
		DestroySemaphoreList(m_DeviceManager.GetVkDevice(), m_AcquireSemaphores);
		if (Result<void> created = CreateSemaphores(); !created)
			return created;

		m_OutOfDate = false;
		m_RecreateCount++;
		return CreateSwapchain();
	}

	Result<void> VulkanSwapchain::CreateSwapchain()
	{
		const auto& vkd = VULKAN_HPP_DEFAULT_DISPATCHER;
		const VkDevice device = m_DeviceManager.GetVkDevice();
		const VkPhysicalDevice physicalDevice = m_DeviceManager.GetPhysicalDevice();

		m_CreatedFramebufferSize = m_Window.GetFramebufferSize();

		VkSurfaceCapabilitiesKHR capabilities = {};
		VkResult result = vkd.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, m_Surface, &capabilities);
		if (result == VK_ERROR_SURFACE_LOST_KHR)
			m_SurfaceLost = true;
		if (result != VK_SUCCESS)
			return Error("vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed: {}", VulkanResultToString(result));

		const VkExtent2D extent = ChooseSwapchainExtent(capabilities, m_CreatedFramebufferSize);
		if (extent.width == 0 || extent.height == 0)
		{
			// Minimized: no swapchain until the window has a size again.
			DestroySwapchain(m_Swapchain);
			m_Swapchain = VK_NULL_HANDLE;
			DestroySemaphoreList(device, m_PresentSemaphores);
			m_Extent = {};
			return {};
		}

		std::vector<VkSurfaceFormatKHR> formats;
		uint32_t formatCount = 0;
		vkd.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, m_Surface, &formatCount, nullptr);
		formats.resize(formatCount);
		vkd.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, m_Surface, &formatCount, formats.data());
		formats.resize(formatCount);
		const std::optional<SurfaceFormatChoice> format = ChooseSurfaceFormat(formats);
		if (!format)
			return Error("the window surface offers no supported format (BGRA8/RGBA8 with the sRGB non-linear color space)");

		std::vector<VkPresentModeKHR> presentModes;
		uint32_t presentModeCount = 0;
		vkd.vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, m_Surface, &presentModeCount, nullptr);
		presentModes.resize(presentModeCount);
		vkd.vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, m_Surface, &presentModeCount, presentModes.data());
		presentModes.resize(presentModeCount);
		const VkPresentModeKHR presentMode = ChoosePresentMode(presentModes, m_VSync);

		// NVRHI clears with vkCmdClearColorImage, which needs TRANSFER_DST.
		const VkImageUsageFlags usage = static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) | static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_DST_BIT);
		if ((capabilities.supportedUsageFlags & usage) != usage)
			return Error("the window surface does not support color attachment and transfer destination images");

		const VkSwapchainKHR oldSwapchain = m_Swapchain;
		VkSwapchainCreateInfoKHR info = {};
		info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
		info.surface = m_Surface;
		info.minImageCount = ChooseSwapchainImageCount(capabilities);
		info.imageFormat = format->SurfaceFormat.format;
		info.imageColorSpace = format->SurfaceFormat.colorSpace;
		info.imageExtent = extent;
		info.imageArrayLayers = 1;
		info.imageUsage = usage;
		info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
		info.preTransform = capabilities.currentTransform;
		info.compositeAlpha = ChooseCompositeAlpha(capabilities.supportedCompositeAlpha);
		info.presentMode = presentMode;
		info.clipped = VK_TRUE;
		info.oldSwapchain = oldSwapchain;

		VkSwapchainKHR swapchain = VK_NULL_HANDLE;
		result = vkd.vkCreateSwapchainKHR(device, &info, nullptr, &swapchain);
		// The old swapchain is retired whether or not creation succeeded.
		DestroySwapchain(oldSwapchain);
		m_Swapchain = VK_NULL_HANDLE;
		DestroySemaphoreList(device, m_PresentSemaphores);
		if (result != VK_SUCCESS)
		{
			m_Extent = {};
			if (result == VK_ERROR_SURFACE_LOST_KHR)
				m_SurfaceLost = true;
			return Error("vkCreateSwapchainKHR failed: {}", VulkanResultToString(result));
		}
		m_Swapchain = swapchain;
		m_Extent = extent;
		m_Format = format->Format;
		m_IsSrgb = format->IsSrgb;

		std::vector<VkImage> images;
		uint32_t imageCount = 0;
		vkd.vkGetSwapchainImagesKHR(device, m_Swapchain, &imageCount, nullptr);
		images.resize(imageCount);
		result = vkd.vkGetSwapchainImagesKHR(device, m_Swapchain, &imageCount, images.data());
		if (result != VK_SUCCESS || imageCount == 0)
		{
			DestroySwapchain(m_Swapchain);
			m_Swapchain = VK_NULL_HANDLE;
			m_Extent = {};
			return Error("vkGetSwapchainImagesKHR failed: {}", VulkanResultToString(result));
		}

		nvrhi::IDevice* nvrhiDevice = m_DeviceManager.GetNvrhiDevice();
		for (uint32_t index = 0; index < imageCount; index++)
		{
			nvrhi::TextureDesc desc;
			desc.setWidth(extent.width)
				.setHeight(extent.height)
				.setFormat(m_Format)
				.setIsRenderTarget(true)
				.setDebugName(fmt::format("Swapchain Image {}", index))
				// The image starts and ends every command list in the present state. Its first use
				// starts from an undefined layout (NVRHI's keepInitialState handling).
				.enableAutomaticStateTracking(nvrhi::ResourceStates::Present);
			desc.isShaderResource = false; // no SAMPLED usage

			nvrhi::TextureHandle texture = nvrhiDevice->createHandleForNativeTexture(nvrhi::ObjectTypes::VK_Image, nvrhi::Object(images[index]), desc);
			nvrhi::FramebufferHandle framebuffer = texture ? nvrhiDevice->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(texture)) : nullptr;
			VkSemaphore presentSemaphore = CreateBinarySemaphore(device);
			if (!texture || !framebuffer || presentSemaphore == VK_NULL_HANDLE)
			{
				if (presentSemaphore != VK_NULL_HANDLE)
					m_PresentSemaphores.push_back(presentSemaphore);
				ReleaseImages();
				DestroySemaphoreList(device, m_PresentSemaphores);
				DestroySwapchain(m_Swapchain);
				m_Swapchain = VK_NULL_HANDLE;
				m_Extent = {};
				return Error("cannot wrap swapchain image {} for NVRHI", index);
			}
			m_Images.push_back(texture);
			m_Framebuffers.push_back(framebuffer);
			m_PresentSemaphores.push_back(presentSemaphore);
		}

		MP_CORE_INFO("Swapchain {}x{}, {} images, {}, {} presentation", extent.width, extent.height, imageCount, nvrhi::getFormatInfo(m_Format).name, PresentModeToString(presentMode));
		return {};
	}

	void VulkanSwapchain::DestroySwapchain(VkSwapchainKHR swapchain)
	{
		if (swapchain != VK_NULL_HANDLE)
			VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroySwapchainKHR(m_DeviceManager.GetVkDevice(), swapchain, nullptr);
	}

	void VulkanSwapchain::ReleaseImages()
	{
		m_Framebuffers.clear();
		m_Images.clear();
		m_ImageAcquired = false;
	}

	Result<void> VulkanSwapchain::CreateSemaphores()
	{
		const VkDevice device = m_DeviceManager.GetVkDevice();
		for (uint32_t slot = 0; slot < m_FramesInFlight; slot++)
		{
			const VkSemaphore semaphore = CreateBinarySemaphore(device);
			if (semaphore == VK_NULL_HANDLE)
				return Error("cannot create the swapchain's acquire semaphores");
			m_AcquireSemaphores.push_back(semaphore);
		}
		return {};
	}

	void VulkanSwapchain::DestroySemaphores()
	{
		const VkDevice device = m_DeviceManager.GetVkDevice();
		DestroySemaphoreList(device, m_AcquireSemaphores);
		DestroySemaphoreList(device, m_PresentSemaphores);
	}

	bool VulkanSwapchain::RecreateSurface()
	{
		nvrhi::IDevice* device = m_DeviceManager.GetNvrhiDevice();
		device->waitForIdle();
		ReleaseImages();
		device->runGarbageCollection();
		DestroySwapchain(m_Swapchain);
		m_Swapchain = VK_NULL_HANDLE;
		m_Extent = {};
		DestroySemaphoreList(m_DeviceManager.GetVkDevice(), m_PresentSemaphores);
		if (m_Surface != VK_NULL_HANDLE)
			VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroySurfaceKHR(m_DeviceManager.GetInstance(), m_Surface, nullptr);
		m_Surface = VK_NULL_HANDLE;

		if (Result<void> created = CreateSurface(); !created)
		{
			MP_CORE_ERROR("Cannot recreate the lost window surface: {}", created.GetError());
			return false;
		}
		m_SurfaceLost = false;
		m_OutOfDate = true;
		return true;
	}

	void VulkanSwapchain::LogAcquireTimeout()
	{
		if (m_AcquireTimeouts % AcquireTimeoutLogInterval == 0)
			MP_CORE_WARN("Acquiring a swapchain image timed out ({} time(s) in a row); skipping the frame", m_AcquireTimeouts + 1);
		m_AcquireTimeouts++;
	}

}
