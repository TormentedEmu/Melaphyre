#pragma once

#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Renderer/GraphicsTypes.h"
#include "Platform/Vulkan/VulkanLoader.h"

#include <nvrhi/nvrhi.h>

#include <atomic>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// How one validation message is logged and whether it counts as a failure.
	struct ValidationMessagePolicy
	{
		LogLevel Level = LogLevel::Info;
		bool Counted = false;
	};

	// Vulkan debug-utils messages: every error, and warnings of the validation and performance types,
	// count. Warnings of the general type only (the loader; implicit layers of other software warn on
	// some machines) are logged without counting; general-type errors (the loader finding no driver)
	// count but are logged as warnings, so a machine without a GPU logs no engine error when headless
	// runs start without graphics. Info and verbose messages are traces.
	ValidationMessagePolicy ClassifyVulkanMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types);
	// NVRHI messages: warnings, errors and fatal errors count; info messages are traces.
	ValidationMessagePolicy ClassifyNvrhiMessage(nvrhi::MessageSeverity severity);

	// Receives the Vulkan debug-utils callback and NVRHI's message callback, logs every message and
	// counts the ones that indicate a bug (Docs/Design/Renderer-RHI.md §7.3). Thread-safe: the
	// debug-utils callback may run on any thread that calls Vulkan. Owned by GraphicsDevice; it
	// outlives the NVRHI device and the Vulkan instance.
	class ValidationMessageSink final : public nvrhi::IMessageCallback
	{
	public:
		// Counted messages kept for TakeMessages() (the oldest are dropped beyond this).
		static constexpr size_t MaxStoredMessages = 64;

		ValidationMessageSink() = default;
		~ValidationMessageSink() override = default;

		// nvrhi::IMessageCallback
		void message(nvrhi::MessageSeverity severity, const char* messageText) override;

		// PFN_vkDebugUtilsMessengerCallbackEXT; `userData` is the sink.
		static VKAPI_ATTR VkBool32 VKAPI_CALL DebugUtilsCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const VkDebugUtilsMessengerCallbackDataEXT* data, void* userData);

		ValidationMessageStats GetStats() const;
		// The counted messages stored since the last call (at most MaxStoredMessages, oldest first).
		std::vector<std::string> TakeMessages();
		// NVRHI reported "Device Removed!" (vkQueueSubmit returned VK_ERROR_DEVICE_LOST).
		bool IsDeviceRemovedReported() const { return m_DeviceRemoved.load(); }
	private:
		void Record(const ValidationMessagePolicy& policy, bool fromVulkan, std::string text);
	private:
		std::atomic<uint64_t> m_VulkanMessages = 0;
		std::atomic<uint64_t> m_NvrhiMessages = 0;
		std::atomic<bool> m_DeviceRemoved = false;
		std::mutex m_MessagesMutex;
		std::deque<std::string> m_Messages;
	};

}
