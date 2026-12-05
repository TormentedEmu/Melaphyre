#include "mppch.h"
#include "VulkanValidation.h"

namespace Melaphyre {

	namespace {

		// NVRHI's text when vkQueueSubmit fails with VK_ERROR_DEVICE_LOST (vulkan-queue.cpp).
		constexpr std::string_view NvrhiDeviceRemovedMessage = "Device Removed!";

		void LogValidationMessage(LogLevel level, const std::string& text)
		{
			switch (level)
			{
				case LogLevel::Trace:
				case LogLevel::Debug: MP_CORE_TRACE("{}", text); break;
				case LogLevel::Info: MP_CORE_INFO("{}", text); break;
				case LogLevel::Warning: MP_CORE_WARN("{}", text); break;
				case LogLevel::Error: MP_CORE_ERROR("{}", text); break;
				case LogLevel::Critical: MP_CORE_CRITICAL("{}", text); break;
			}
		}

	}

	ValidationMessagePolicy ClassifyVulkanMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types)
	{
		constexpr VkDebugUtilsMessageTypeFlagsEXT bugTypes = static_cast<VkDebugUtilsMessageTypeFlagsEXT>(VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) | static_cast<VkDebugUtilsMessageTypeFlagsEXT>(VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT);

		// Errors of the general type only come from the loader and describe the machine's Vulkan setup
		// ("Found no drivers!" without a GPU): they count, but are logged as warnings, because the engine
		// reports the outcome itself (no device, or starting without graphics).
		if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0)
			return { (types & bugTypes) != 0 ? LogLevel::Error : LogLevel::Warning, true };
		if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0)
			return { LogLevel::Warning, (types & bugTypes) != 0 };
		if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) != 0)
			return { LogLevel::Info, false };
		return { LogLevel::Trace, false };
	}

	ValidationMessagePolicy ClassifyNvrhiMessage(nvrhi::MessageSeverity severity)
	{
		switch (severity)
		{
			case nvrhi::MessageSeverity::Info: return { LogLevel::Trace, false };
			case nvrhi::MessageSeverity::Warning: return { LogLevel::Warning, true };
			case nvrhi::MessageSeverity::Error: return { LogLevel::Error, true };
			case nvrhi::MessageSeverity::Fatal: return { LogLevel::Critical, true };
		}
		return { LogLevel::Error, true };
	}

	void ValidationMessageSink::message(nvrhi::MessageSeverity severity, const char* messageText)
	{
		const std::string_view text = messageText ? std::string_view(messageText) : std::string_view("(no message)");
		if (text == NvrhiDeviceRemovedMessage)
			m_DeviceRemoved = true;
		Record(ClassifyNvrhiMessage(severity), false, fmt::format("NVRHI: {}", text));
	}

	VKAPI_ATTR VkBool32 VKAPI_CALL ValidationMessageSink::DebugUtilsCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const VkDebugUtilsMessengerCallbackDataEXT* data, void* userData)
	{
		auto* sink = static_cast<ValidationMessageSink*>(userData);
		if (!sink || !data)
			return VK_FALSE;

		std::string text = fmt::format("Vulkan: {}: {}", data->pMessageIdName ? data->pMessageIdName : "(no id)", data->pMessage ? data->pMessage : "(no message)");
		// The objects NVRHI named after their debug names (TextureDesc::debugName, ...).
		std::string objects;
		for (uint32_t i = 0; i < data->objectCount; i++)
		{
			if (data->pObjects[i].pObjectName && data->pObjects[i].pObjectName[0] != '\0')
				objects += fmt::format("{}'{}'", objects.empty() ? "" : ", ", data->pObjects[i].pObjectName);
		}
		if (!objects.empty())
			text += fmt::format(" [objects: {}]", objects);

		sink->Record(ClassifyVulkanMessage(severity, types), true, std::move(text));
		// VK_FALSE: the call that triggered the message proceeds (the spec requires it).
		return VK_FALSE;
	}

	ValidationMessageStats ValidationMessageSink::GetStats() const
	{
		ValidationMessageStats stats;
		stats.VulkanMessages = m_VulkanMessages.load();
		stats.NvrhiMessages = m_NvrhiMessages.load();
		return stats;
	}

	std::vector<std::string> ValidationMessageSink::TakeMessages()
	{
		std::scoped_lock lock(m_MessagesMutex);
		std::vector<std::string> messages(std::make_move_iterator(m_Messages.begin()), std::make_move_iterator(m_Messages.end()));
		m_Messages.clear();
		return messages;
	}

	void ValidationMessageSink::Record(const ValidationMessagePolicy& policy, bool fromVulkan, std::string text)
	{
		LogValidationMessage(policy.Level, text);
		if (!policy.Counted)
			return;

		if (fromVulkan)
			m_VulkanMessages++;
		else
			m_NvrhiMessages++;

		std::scoped_lock lock(m_MessagesMutex);
		if (m_Messages.size() == MaxStoredMessages)
			m_Messages.pop_front();
		m_Messages.push_back(std::move(text));
	}

}
