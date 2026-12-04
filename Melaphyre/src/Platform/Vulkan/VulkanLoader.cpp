#include "mppch.h"
#include "VulkanLoader.h"

#include <vulkan/vulkan.hpp>

#include <stdexcept>

// The one definition of vulkan.hpp's default dynamic dispatcher in the program, used by NVRHI and by
// the engine. It lives in the translation unit that implements Load(), so the object file is always
// linked from the static library.
VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

namespace Melaphyre {

	namespace {

		Scope<vk::detail::DynamicLoader> s_Library;

	}

	bool VulkanLoader::Load()
	{
		if (s_Library)
			return true;

		try
		{
			// Tries the platform's default names: vulkan-1.dll; libvulkan.so.1, libvulkan.so;
			// libvulkan.dylib, libvulkan.1.dylib, libMoltenVK.dylib.
			s_Library = CreateScope<vk::detail::DynamicLoader>();
		}
		catch (const std::runtime_error& error)
		{
			MP_CORE_ERROR("The Vulkan loader library was not found (install a Vulkan driver): {}", error.what());
			return false;
		}

		const auto getInstanceProcAddr = s_Library->getProcAddress<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
		if (!getInstanceProcAddr)
		{
			MP_CORE_ERROR("The Vulkan loader library does not export vkGetInstanceProcAddr");
			s_Library.reset();
			return false;
		}

		VULKAN_HPP_DEFAULT_DISPATCHER.init(getInstanceProcAddr);
		return true;
	}

	bool VulkanLoader::IsLoaded()
	{
		return s_Library != nullptr;
	}

	PFN_vkGetInstanceProcAddr VulkanLoader::GetInstanceProcAddr()
	{
		return s_Library ? VULKAN_HPP_DEFAULT_DISPATCHER.vkGetInstanceProcAddr : nullptr;
	}

	void VulkanLoader::InitializeInstance(VkInstance instance)
	{
		MP_CORE_ASSERT(s_Library, "VulkanLoader::InitializeInstance() before Load()");
		VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Instance(instance));
	}

	void VulkanLoader::InitializeDevice(VkDevice device)
	{
		MP_CORE_ASSERT(s_Library, "VulkanLoader::InitializeDevice() before Load()");
		VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Device(device));
	}

}
