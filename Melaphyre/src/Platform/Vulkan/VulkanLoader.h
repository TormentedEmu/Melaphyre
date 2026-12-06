#pragma once

// VK_NO_PROTOTYPES is set for every target that uses Vulkan-Headers: Vulkan functions are reached
// through the vulkan.hpp dispatcher (VULKAN_HPP_DEFAULT_DISPATCHER), never linked statically.
#include "Melaphyre/Core/Result.h"

#include <vulkan/vulkan.h>

namespace Melaphyre {

	// Opens the Vulkan loader library at run time (vulkan-1.dll, libvulkan.so.1, libvulkan.dylib) and
	// initializes the process-wide vulkan.hpp dispatcher, whose storage this module defines
	// (Docs/Design/Renderer-RHI.md §4). Executables start on machines without Vulkan; graphics then
	// report "loader not found". The library stays loaded for the lifetime of the process, because
	// GLFW and the dispatcher keep pointers into it.
	//
	// The dispatcher holds the device-level function pointers of the last InitializeDevice() call,
	// which is why one Vulkan device exists per process (GraphicsDevice enforces it).
	class VulkanLoader
	{
	public:
		// Loads the library and the global functions; idempotent. The error says why when no usable
		// Vulkan loader is installed. Nothing is logged: a missing loader is fatal only to callers that
		// need graphics (a window), while headless runs go on without them (macOS runners have none).
		static Result<void> Load();
		static bool IsLoaded();
		// Null until Load() succeeded.
		static PFN_vkGetInstanceProcAddr GetInstanceProcAddr();

		// Loads the instance-level functions of `instance` into the dispatcher.
		static void InitializeInstance(VkInstance instance);
		// Loads the device-level functions of `device` into the dispatcher (no loader trampolines).
		static void InitializeDevice(VkDevice device);
	};

}
