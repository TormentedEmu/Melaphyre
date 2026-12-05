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

	// The pMessageIdName of every message the Vulkan loader itself sends.
	inline constexpr std::string_view VulkanLoaderMessageId = "Loader Message";

	// How one validation message is logged and whether it counts as a failure.
	struct ValidationMessagePolicy
	{
		LogLevel Level = LogLevel::Info;
		bool Counted = false;
		// A loader warning or error: a report on the machine's Vulkan installation, tallied apart.
		bool Loader = false;
	};

	// Vulkan debug-utils messages: every error, and warnings of the validation and performance types,
	// count; general-type errors are logged as warnings. Messages of the Vulkan loader
	// (`messageIdName` VulkanLoaderMessageId) never count: they describe the machine, not the engine's
	// use of Vulkan (no driver found, a duplicate or broken implicit layer that other software
	// registered, such as an overlay whose manifest was uninstalled), so they must not fail tests or an
	// exported game's verification. Their warnings and errors are logged as warnings, so a machine
	// without a GPU logs no engine error when headless runs start without graphics. Info and verbose
	// messages are traces.
	ValidationMessagePolicy ClassifyVulkanMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, std::string_view messageIdName = {});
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
		std::atomic<uint64_t> m_LoaderMessages = 0;
		std::atomic<bool> m_DeviceRemoved = false;
		std::mutex m_MessagesMutex;
		std::deque<std::string> m_Messages;
	};

}
