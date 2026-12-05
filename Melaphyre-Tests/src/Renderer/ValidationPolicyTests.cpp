#include <doctest/doctest.h>

#include "Platform/Vulkan/VulkanValidation.h"

#include <string>

using namespace Melaphyre;

namespace {

	constexpr VkDebugUtilsMessageTypeFlagsEXT General = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
	constexpr VkDebugUtilsMessageTypeFlagsEXT Validation = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
	constexpr VkDebugUtilsMessageTypeFlagsEXT Performance = VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;

	VkBool32 SendVulkanMessage(ValidationMessageSink& sink, VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const char* text, const char* objectName = nullptr, const char* messageIdName = "VUID-Test")
	{
		VkDebugUtilsObjectNameInfoEXT object = {};
		object.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
		object.objectType = VK_OBJECT_TYPE_IMAGE;
		object.pObjectName = objectName;

		VkDebugUtilsMessengerCallbackDataEXT data = {};
		data.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CALLBACK_DATA_EXT;
		data.pMessageIdName = messageIdName;
		data.pMessage = text;
		data.objectCount = objectName ? 1 : 0;
		data.pObjects = objectName ? &object : nullptr;
		return ValidationMessageSink::DebugUtilsCallback(severity, types, &data, &sink);
	}

}

TEST_SUITE("Renderer")
{
	TEST_CASE("Validation: Vulkan errors and validation or performance warnings count, general warnings do not")
	{
		ValidationMessagePolicy policy = ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, Validation);
		CHECK(policy.Counted);
		CHECK_FALSE(policy.Loader);
		CHECK(policy.Level == LogLevel::Error);
		// General-type errors of senders other than the loader count, logged as warnings.
		policy = ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, General);
		CHECK(policy.Counted);
		CHECK(policy.Level == LogLevel::Warning);
		CHECK(ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, General | Validation).Level == LogLevel::Error);

		policy = ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, Validation);
		CHECK(policy.Counted);
		CHECK(policy.Level == LogLevel::Warning);
		CHECK(ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, Performance).Counted);
		CHECK(ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, General | Validation).Counted);

		policy = ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, General);
		CHECK_FALSE(policy.Counted);
		CHECK(policy.Level == LogLevel::Warning);

		CHECK_FALSE(ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT, Validation).Counted);
		CHECK(ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT, Validation).Level == LogLevel::Trace);
	}

	TEST_CASE("Validation: Vulkan loader messages describe the machine and never count (regression)")
	{
		// A missing manifest of another program's implicit layer (an uninstalled overlay) made the loader
		// log an error, which failed every GPU test, smoke run and export verification on that machine.
		ValidationMessagePolicy policy = ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, General, VulkanLoaderMessageId);
		CHECK_FALSE(policy.Counted);
		CHECK(policy.Loader);
		CHECK(policy.Level == LogLevel::Warning);
		policy = ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, General, VulkanLoaderMessageId);
		CHECK_FALSE(policy.Counted);
		CHECK(policy.Loader);
		CHECK(policy.Level == LogLevel::Warning);
		// Informational loader output is neither counted nor tallied.
		policy = ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT, General, VulkanLoaderMessageId);
		CHECK_FALSE(policy.Counted);
		CHECK_FALSE(policy.Loader);
		CHECK(policy.Level == LogLevel::Info);
		CHECK(ClassifyVulkanMessage(VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT, General, VulkanLoaderMessageId).Level == LogLevel::Trace);

		ValidationMessageSink sink;
		SendVulkanMessage(sink, VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, General, "loader_get_json: Failed to open JSON file C:\\Overlay\\Layer.json", nullptr, "Loader Message");
		SendVulkanMessage(sink, VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, General, "Removing layer X because it is a duplicate", nullptr, "Loader Message");
		SendVulkanMessage(sink, VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, Validation, "bad layout");
		const ValidationMessageStats stats = sink.GetStats();
		CHECK(stats.LoaderMessages == 2);
		CHECK(stats.VulkanMessages == 1);
		CHECK(stats.GetTotal() == 1);
		const std::vector<std::string> messages = sink.TakeMessages();
		REQUIRE(messages.size() == 1);
		CHECK(messages[0].find("bad layout") != std::string::npos);
	}

	TEST_CASE("Validation: NVRHI warnings and errors count, info messages do not")
	{
		CHECK_FALSE(ClassifyNvrhiMessage(nvrhi::MessageSeverity::Info).Counted);
		CHECK(ClassifyNvrhiMessage(nvrhi::MessageSeverity::Info).Level == LogLevel::Trace);
		CHECK(ClassifyNvrhiMessage(nvrhi::MessageSeverity::Warning).Counted);
		CHECK(ClassifyNvrhiMessage(nvrhi::MessageSeverity::Error).Level == LogLevel::Error);
		CHECK(ClassifyNvrhiMessage(nvrhi::MessageSeverity::Fatal).Level == LogLevel::Critical);
	}

	TEST_CASE("Validation: the sink counts per source and keeps the counted messages with object names")
	{
		ValidationMessageSink sink;
		CHECK(SendVulkanMessage(sink, VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, Validation, "bad layout", "Shadow Map") == VK_FALSE);
		SendVulkanMessage(sink, VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, General, "duplicate implicit layer");
		sink.message(nvrhi::MessageSeverity::Warning, "Unknown prior state of texture X");
		sink.message(nvrhi::MessageSeverity::Info, "just information");

		const ValidationMessageStats stats = sink.GetStats();
		CHECK(stats.VulkanMessages == 1);
		CHECK(stats.NvrhiMessages == 1);
		CHECK(stats.GetTotal() == 2);

		const std::vector<std::string> messages = sink.TakeMessages();
		REQUIRE(messages.size() == 2);
		CHECK(messages[0].find("VUID-Test") != std::string::npos);
		CHECK(messages[0].find("bad layout") != std::string::npos);
		CHECK(messages[0].find("'Shadow Map'") != std::string::npos);
		CHECK(messages[1].find("Unknown prior state") != std::string::npos);
		CHECK(sink.TakeMessages().empty());
		CHECK(sink.GetStats().GetTotal() == 2); // counters are not reset by taking messages
		CHECK_FALSE(sink.IsDeviceRemovedReported());
	}

	TEST_CASE("Validation: the sink keeps a bounded number of messages and notices device removal")
	{
		ValidationMessageSink sink;
		for (size_t i = 0; i < ValidationMessageSink::MaxStoredMessages + 10; i++)
			sink.message(nvrhi::MessageSeverity::Error, ("error " + std::to_string(i)).c_str());
		sink.message(nvrhi::MessageSeverity::Error, nullptr);

		const std::vector<std::string> messages = sink.TakeMessages();
		CHECK(messages.size() == ValidationMessageSink::MaxStoredMessages);
		CHECK(messages.front().find("error 11") != std::string::npos); // the oldest were dropped
		CHECK(sink.GetStats().NvrhiMessages == ValidationMessageSink::MaxStoredMessages + 11);

		sink.message(nvrhi::MessageSeverity::Error, "Device Removed!");
		CHECK(sink.IsDeviceRemovedReported());
	}

	TEST_CASE("Validation: the debug callback ignores missing data")
	{
		CHECK(ValidationMessageSink::DebugUtilsCallback(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, Validation, nullptr, nullptr) == VK_FALSE);
		ValidationMessageSink sink;
		VkDebugUtilsMessengerCallbackDataEXT data = {};
		data.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CALLBACK_DATA_EXT;
		CHECK(ValidationMessageSink::DebugUtilsCallback(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, Validation, &data, &sink) == VK_FALSE);
		CHECK(sink.GetStats().VulkanMessages == 1);
	}
}
