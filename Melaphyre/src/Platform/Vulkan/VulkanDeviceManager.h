#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Renderer/GraphicsTypes.h"
#include "Platform/Vulkan/VulkanLoader.h"

#include <nvrhi/vulkan.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Melaphyre {

	class ValidationMessageSink;

	// Owns the Vulkan instance and debug messenger, the logical device with its one graphics queue,
	// and the NVRHI device on top of them (Docs/Design/Renderer-RHI.md §5-§7). Internal to
	// GraphicsDevice, which drives creation in two steps around the window surface:
	//
	//   CreateInstance() -> (the swapchain creates the surface) -> CreateDevice(surface)
	//
	// Every Vulkan call goes through the dispatcher's C function pointers and never throws. NVRHI's
	// constructor may throw std::system_error (out of memory, device lost); CreateDevice() catches it.
	class VulkanDeviceManager
	{
	public:
		VulkanDeviceManager(const GraphicsDeviceSpecification& specification, ValidationMessageSink& validationSink);
		~VulkanDeviceManager();

		VulkanDeviceManager(const VulkanDeviceManager&) = delete;
		VulkanDeviceManager& operator=(const VulkanDeviceManager&) = delete;

		// Opens the loader and creates the instance and the debug messenger. `surfaceExtensions` are the
		// instance extensions the window system needs (empty when headless).
		Result<void> CreateInstance(std::span<const char* const> surfaceExtensions, GraphicsDeviceError& errorCode);
		// Selects a physical device (one that can present to `surface`, unless it is VK_NULL_HANDLE),
		// creates the logical device, its queue and the NVRHI device (wrapped by NVRHI's validation
		// layer when validation is enabled).
		Result<void> CreateDevice(VkSurfaceKHR surface, GraphicsDeviceError& errorCode);
		// Releases the NVRHI validation wrapper and device. Every other NVRHI object must have been
		// released before (with validation on, leaks are reported by vkDestroyDevice).
		void ReleaseNvrhiDevice();

		VkInstance GetInstance() const { return m_Instance; }
		VkPhysicalDevice GetPhysicalDevice() const { return m_PhysicalDevice; }
		VkDevice GetVkDevice() const { return m_Device; }
		VkQueue GetGraphicsQueue() const { return m_GraphicsQueue; }
		uint32_t GetGraphicsQueueFamily() const { return m_GraphicsQueueFamily; }

		// The device rendering code uses: NVRHI's validation wrapper when validation is enabled.
		nvrhi::IDevice* GetNvrhiDevice() const { return m_NvrhiDevice; }
		// The unwrapped Vulkan device, for the Vulkan-only semaphore functions (swapchain).
		nvrhi::vulkan::IDevice* GetNvrhiVulkanDevice() const { return m_NvrhiVulkanDevice; }

		const GraphicsDeviceInfo& GetInfo() const { return m_Info; }
		// Device-local memory use and budget (VK_EXT_memory_budget); nullopt when the device lacks it.
		std::optional<GpuMemoryUsage> GetMemoryUsage() const;
		bool IsDebugUtilsEnabled() const { return m_DebugUtilsEnabled; }

		// Records a transfer-write -> host-read memory barrier into an open command list, so the CPU may
		// read what the list copied once it completed (NVRHI emits none; §10.2).
		void RecordTransferToHostBarrier(nvrhi::ICommandList* commandList) const;
		// Injects a message into the debug-utils messengers (vkSubmitDebugUtilsMessageEXT), for tests of
		// the validation plumbing. Does nothing without VK_EXT_debug_utils.
		void SubmitDebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const char* messageIdName, const char* message) const;
	private:
		Result<void> CreateLogicalDevice(GraphicsDeviceError& errorCode);
		Result<void> CreateNvrhiDevice(GraphicsDeviceError& errorCode);
	private:
		GraphicsDeviceSpecification m_Specification;
		ValidationMessageSink& m_ValidationSink;

		VkInstance m_Instance = VK_NULL_HANDLE;
		VkDebugUtilsMessengerEXT m_Messenger = VK_NULL_HANDLE;
		VkPhysicalDevice m_PhysicalDevice = VK_NULL_HANDLE;
		VkDevice m_Device = VK_NULL_HANDLE;
		VkQueue m_GraphicsQueue = VK_NULL_HANDLE;
		uint32_t m_GraphicsQueueFamily = 0;
		VkSurfaceKHR m_Surface = VK_NULL_HANDLE;

		bool m_ValidationEnabled = false;
		bool m_SyncValidationEnabled = false;
		bool m_DebugUtilsEnabled = false;
		bool m_PortabilitySubset = false;
		bool m_MemoryBudgetSupported = false;
		std::vector<const char*> m_InstanceExtensions;
		std::vector<const char*> m_DeviceExtensions;

		nvrhi::vulkan::DeviceHandle m_NvrhiVulkanDevice;
		nvrhi::DeviceHandle m_NvrhiDevice;
		GraphicsDeviceInfo m_Info;
	};

}
