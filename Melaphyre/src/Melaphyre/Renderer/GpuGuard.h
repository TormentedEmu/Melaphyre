#pragma once

#include "Melaphyre/Renderer/GraphicsDevice.h"

#include <string_view>
#include <system_error>
#include <utility>

namespace Melaphyre {

	// The one place where GPU exceptions stop (Docs/Design/Renderer-RHI.md §11). NVRHI calls
	// vulkan.hpp functions that report device loss and out-of-memory as vk::SystemError (a
	// std::system_error); every Renderer entry point that calls NVRHI runs its body through
	// RunGpuWork(), so no exception crosses a module API. The failure marks the device lost (logged
	// once); afterwards every guarded call is skipped and the application shuts down cleanly.
	//
	// Returns true when `work` ran to completion.
	template<typename Function>
	bool RunGpuWork(GraphicsDevice& device, std::string_view operation, Function&& work)
	{
		if (device.IsLost())
			return false;

		try
		{
			std::forward<Function>(work)();
			return true;
		}
		catch (const std::system_error& error)
		{
			device.MarkLost(operation, error.what());
			return false;
		}
	}

}
