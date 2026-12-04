#pragma once

#include "Melaphyre/Core/Result.h"
#include "Platform/Vulkan/VulkanLoader.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <vector>

namespace Melaphyre {

	class VulkanDeviceManager;
	class Window;

	// What an acquire or present did.
	enum class SwapchainStatus
	{
		Ok = 0,     // an image was acquired / presented
		NoImage,    // nothing to draw into this frame (minimized, out of date, timeout): not an error
		DeviceLost  // fatal: the device must be considered lost
	};

	// The window surface and its swapchain on top of NVRHI (Docs/Design/Renderer-RHI.md §9). Owns the
	// VkSurfaceKHR, the VkSwapchainKHR, NVRHI handles and framebuffers for its images, one acquire
	// semaphore per frame in flight and one present semaphore per image. Main thread only.
	//
	// The swapchain is recreated when the window's framebuffer size changes (the size is re-read every
	// acquire), when acquire/present report it out of date or suboptimal, and when VSync changes. A
	// minimized window (zero size) has no swapchain; frames then have no back buffer.
	class VulkanSwapchain
	{
	public:
		// The instance extensions the window system needs for surfaces (GLFW must be initialized).
		static Result<std::vector<const char*>> GetRequiredInstanceExtensions();

		VulkanSwapchain(VulkanDeviceManager& deviceManager, Window& window, bool vsync, uint32_t framesInFlight);
		~VulkanSwapchain();

		VulkanSwapchain(const VulkanSwapchain&) = delete;
		VulkanSwapchain& operator=(const VulkanSwapchain&) = delete;

		// Creates the window surface; needs the instance (before the device: device selection checks
		// that the device can present to it).
		Result<void> CreateSurface();
		VkSurfaceKHR GetSurface() const { return m_Surface; }
		// Creates the semaphores and the first swapchain; needs the NVRHI device.
		Result<void> Initialize();
		// Releases every NVRHI object (images, framebuffers, the present command list) before the NVRHI
		// device is destroyed.
		void ReleaseNvrhiResources();

		// Acquires the next image for frame-in-flight `slot` and makes the next command list submitted
		// to the graphics queue wait for it. Recreates the swapchain first when needed.
		SwapchainStatus Acquire(uint32_t slot);
		// Transitions the acquired image to the present state and presents it.
		SwapchainStatus Present();

		void MarkOutOfDate() { m_OutOfDate = true; }
		void SetVSync(bool vsync);
		bool IsVSync() const { return m_VSync; }

		// The acquired image and its framebuffer (null when nothing is acquired). Calling either marks
		// the back buffer as used this frame, so Present() does not clear it.
		nvrhi::ITexture* GetCurrentImage();
		nvrhi::IFramebuffer* GetCurrentFramebuffer();
		bool HasAcquiredImage() const { return m_ImageAcquired; }
		// One of the swapchain's images (they cannot be copied from: no TRANSFER_SRC usage).
		bool IsSwapchainImage(const nvrhi::ITexture* texture) const;

		nvrhi::Format GetFormat() const { return m_Format; }
		bool IsSrgbFormat() const { return m_IsSrgb; }
		uint32_t GetWidth() const { return m_Extent.width; }
		uint32_t GetHeight() const { return m_Extent.height; }
		uint32_t GetImageCount() const { return static_cast<uint32_t>(m_Images.size()); }
		uint64_t GetPresentCount() const { return m_PresentCount; }
		uint64_t GetRecreateCount() const { return m_RecreateCount; }
	private:
		Result<void> Recreate();
		Result<void> CreateSwapchain();
		void DestroySwapchain(VkSwapchainKHR swapchain);
		void ReleaseImages();
		Result<void> CreateSemaphores();
		void DestroySemaphores();
		bool RecreateSurface();
		void LogAcquireTimeout();
	private:
		VulkanDeviceManager& m_DeviceManager;
		Window& m_Window;
		bool m_VSync = true;
		uint32_t m_FramesInFlight = 2;

		VkSurfaceKHR m_Surface = VK_NULL_HANDLE;
		VkSwapchainKHR m_Swapchain = VK_NULL_HANDLE;
		VkExtent2D m_Extent = {};
		glm::uvec2 m_CreatedFramebufferSize = glm::uvec2(0); // the window size the swapchain was made for
		nvrhi::Format m_Format = nvrhi::Format::UNKNOWN;
		bool m_IsSrgb = false;

		std::vector<VkSemaphore> m_AcquireSemaphores; // one per frame in flight
		std::vector<VkSemaphore> m_PresentSemaphores; // one per swapchain image
		std::vector<nvrhi::TextureHandle> m_Images;
		std::vector<nvrhi::FramebufferHandle> m_Framebuffers;
		nvrhi::CommandListHandle m_PresentCommandList;

		uint32_t m_ImageIndex = 0;
		bool m_ImageAcquired = false;
		bool m_ImageRequested = false;
		bool m_OutOfDate = false;
		bool m_SurfaceLost = false;
		uint64_t m_PresentCount = 0;
		uint64_t m_RecreateCount = 0;
		uint32_t m_AcquireTimeouts = 0;
	};

}
