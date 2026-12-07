#include "mppch.h"
#include "VulkanDeviceManager.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Renderer/GpuProfiler.h"
#include "Platform/Vulkan/VulkanUtils.h"
#include "Platform/Vulkan/VulkanValidation.h"

#include <nvrhi/validation.h>
#include <vulkan/vulkan.hpp>

#include <system_error>

namespace Melaphyre {

	namespace {

		constexpr const char* ValidationLayerName = "VK_LAYER_KHRONOS_validation";
		// The macro lives in vulkan_beta.h, which needs VK_ENABLE_BETA_EXTENSIONS.
		constexpr const char* PortabilitySubsetExtensionName = "VK_KHR_portability_subset";
		constexpr const char* PreferredDeviceVariable = "MP_VULKAN_DEVICE";

		// The Vulkan 1.0-1.3 feature structures, chained in place (pNext points into the object, so it
		// is never copied).
		struct DeviceFeatures
		{
			VkPhysicalDeviceFeatures2 Core = {};
			VkPhysicalDeviceVulkan11Features Vulkan11 = {};
			VkPhysicalDeviceVulkan12Features Vulkan12 = {};
			VkPhysicalDeviceVulkan13Features Vulkan13 = {};

			DeviceFeatures()
			{
				Core.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
				Core.pNext = &Vulkan11;
				Vulkan11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
				Vulkan11.pNext = &Vulkan12;
				Vulkan12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
				Vulkan12.pNext = &Vulkan13;
				Vulkan13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
			}

			DeviceFeatures(const DeviceFeatures&) = delete;
			DeviceFeatures& operator=(const DeviceFeatures&) = delete;
		};

		// Optional features (§7.1): enabled exactly when the device reports them.
		constexpr VkBool32 VkPhysicalDeviceFeatures::* OptionalCoreFeatures[] = {
			&VkPhysicalDeviceFeatures::samplerAnisotropy,
			&VkPhysicalDeviceFeatures::fillModeNonSolid,
			&VkPhysicalDeviceFeatures::independentBlend,
			&VkPhysicalDeviceFeatures::depthBiasClamp,
			&VkPhysicalDeviceFeatures::imageCubeArray,
			&VkPhysicalDeviceFeatures::textureCompressionBC,
			&VkPhysicalDeviceFeatures::multiDrawIndirect,
		};

		constexpr VkBool32 VkPhysicalDeviceVulkan12Features::* DescriptorIndexingFeatures[] = {
			&VkPhysicalDeviceVulkan12Features::descriptorBindingPartiallyBound,
			&VkPhysicalDeviceVulkan12Features::runtimeDescriptorArray,
			&VkPhysicalDeviceVulkan12Features::descriptorBindingSampledImageUpdateAfterBind,
			&VkPhysicalDeviceVulkan12Features::descriptorBindingStorageImageUpdateAfterBind,
			&VkPhysicalDeviceVulkan12Features::descriptorBindingStorageBufferUpdateAfterBind,
			&VkPhysicalDeviceVulkan12Features::descriptorBindingUniformTexelBufferUpdateAfterBind,
			&VkPhysicalDeviceVulkan12Features::descriptorBindingStorageTexelBufferUpdateAfterBind,
			&VkPhysicalDeviceVulkan12Features::descriptorBindingUpdateUnusedWhilePending,
			&VkPhysicalDeviceVulkan12Features::shaderSampledImageArrayNonUniformIndexing,
		};

		constexpr VkBool32 VkPhysicalDeviceVulkan12Features::* OptionalVulkan12Features[] = {
			&VkPhysicalDeviceVulkan12Features::samplerFilterMinmax,
			&VkPhysicalDeviceVulkan12Features::drawIndirectCount,
			&VkPhysicalDeviceVulkan12Features::samplerMirrorClampToEdge,
			&VkPhysicalDeviceVulkan12Features::descriptorBindingUniformBufferUpdateAfterBind,
		};

		// Calls a two-step vkEnumerate*/vkGet* function (count, then data), retrying on VK_INCOMPLETE.
		// Empty on failure.
		template<typename T, typename Function>
		std::vector<T> EnumerateVulkan(Function&& function)
		{
			std::vector<T> items;
			VkResult result = VK_INCOMPLETE;
			while (result == VK_INCOMPLETE)
			{
				uint32_t count = 0;
				result = function(&count, nullptr);
				if (result != VK_SUCCESS || count == 0)
					return {};
				items.resize(count);
				result = function(&count, items.data());
				items.resize(count);
			}
			return result == VK_SUCCESS ? items : std::vector<T>();
		}

		bool HasExtension(const std::vector<VkExtensionProperties>& extensions, std::string_view name)
		{
			return std::any_of(extensions.begin(), extensions.end(), [&](const VkExtensionProperties& extension) { return name == extension.extensionName; });
		}

		GraphicsDeviceError ToInstanceCreationError(VkResult result)
		{
			switch (result)
			{
				case VK_ERROR_INCOMPATIBLE_DRIVER: return GraphicsDeviceError::NoVulkanDriver;
				case VK_ERROR_LAYER_NOT_PRESENT: return GraphicsDeviceError::ValidationLayerMissing;
				default: return GraphicsDeviceError::InstanceCreationFailed;
			}
		}

		struct CandidateDetails
		{
			VkPhysicalDevice Handle = VK_NULL_HANDLE;
			VkPhysicalDeviceProperties Properties = {};
			uint32_t QueueFamily = 0;
			uint32_t TimestampValidBits = 0;
			bool PortabilitySubset = false;
			bool MemoryBudget = false;
		};

		PhysicalDeviceCandidate DescribePhysicalDevice(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, CandidateDetails& details)
		{
			const auto& vkd = VULKAN_HPP_DEFAULT_DISPATCHER;

			PhysicalDeviceCandidate candidate;
			details.Handle = physicalDevice;
			vkd.vkGetPhysicalDeviceProperties(physicalDevice, &details.Properties);
			candidate.Name = details.Properties.deviceName;
			candidate.Type = details.Properties.deviceType;
			candidate.ApiVersion = details.Properties.apiVersion;
			// Vulkan 1.3 feature structures must not be queried from older devices.
			if (candidate.ApiVersion < VK_API_VERSION_1_3)
				return candidate;

			DeviceFeatures features;
			vkd.vkGetPhysicalDeviceFeatures2(physicalDevice, &features.Core);
			candidate.TimelineSemaphore = features.Vulkan12.timelineSemaphore == VK_TRUE;
			candidate.Synchronization2 = features.Vulkan13.synchronization2 == VK_TRUE;
			candidate.DynamicRendering = features.Vulkan13.dynamicRendering == VK_TRUE;

			uint32_t familyCount = 0;
			vkd.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &familyCount, nullptr);
			std::vector<VkQueueFamilyProperties> families(familyCount);
			vkd.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &familyCount, families.data());
			constexpr VkQueueFlags required = static_cast<VkQueueFlags>(VK_QUEUE_GRAPHICS_BIT) | static_cast<VkQueueFlags>(VK_QUEUE_COMPUTE_BIT);
			for (uint32_t family = 0; family < familyCount && !candidate.HasGraphicsQueue; family++)
			{
				if ((families[family].queueFlags & required) != required || families[family].queueCount == 0)
					continue;

				VkBool32 canPresent = VK_TRUE;
				if (surface != VK_NULL_HANDLE && vkd.vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, family, surface, &canPresent) != VK_SUCCESS)
					canPresent = VK_FALSE;
				if (canPresent == VK_TRUE)
				{
					candidate.HasGraphicsQueue = true;
					details.QueueFamily = family;
					details.TimestampValidBits = families[family].timestampValidBits;
				}
			}

			const std::vector<VkExtensionProperties> extensions = EnumerateVulkan<VkExtensionProperties>([&](uint32_t* count, VkExtensionProperties* data) {
				return vkd.vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, count, data);
			});
			candidate.HasSwapchainExtension = HasExtension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
			details.PortabilitySubset = HasExtension(extensions, PortabilitySubsetExtensionName);
			details.MemoryBudget = HasExtension(extensions, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

			if (surface != VK_NULL_HANDLE)
			{
				const std::vector<VkSurfaceFormatKHR> formats = EnumerateVulkan<VkSurfaceFormatKHR>([&](uint32_t* count, VkSurfaceFormatKHR* data) {
					return vkd.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, count, data);
				});
				candidate.HasSurfaceFormat = ChooseSurfaceFormat(formats).has_value();
			}

			// Without a device no buffer exists yet, so every memory type is considered here; the
			// logical device checks the real buffer memory types once it exists.
			VkPhysicalDeviceMemoryProperties memory = {};
			vkd.vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memory);
			candidate.HostMemoryCoherent = IsHostMemoryCoherent(memory, ~0u);
			return candidate;
		}

	}

	VulkanDeviceManager::VulkanDeviceManager(const GraphicsDeviceSpecification& specification, ValidationMessageSink& validationSink)
		: m_Specification(specification), m_ValidationSink(validationSink)
	{
	}

	VulkanDeviceManager::~VulkanDeviceManager()
	{
		ReleaseNvrhiDevice();

		if (!VulkanLoader::IsLoaded())
			return;

		const auto& vkd = VULKAN_HPP_DEFAULT_DISPATCHER;
		if (m_Device != VK_NULL_HANDLE)
		{
			vkd.vkDeviceWaitIdle(m_Device);
			vkd.vkDestroyDevice(m_Device, nullptr);
		}
		if (m_Messenger != VK_NULL_HANDLE)
			vkd.vkDestroyDebugUtilsMessengerEXT(m_Instance, m_Messenger, nullptr);
		if (m_Instance != VK_NULL_HANDLE)
			vkd.vkDestroyInstance(m_Instance, nullptr);
	}

	Result<void> VulkanDeviceManager::CreateInstance(std::span<const char* const> surfaceExtensions, GraphicsDeviceError& errorCode)
	{
		MP_PROFILE_FUNCTION();

		if (Result<void> loaded = VulkanLoader::Load(); !loaded)
		{
			errorCode = GraphicsDeviceError::LoaderNotFound;
			return Error("{}; is a Vulkan driver installed?", loaded.GetError());
		}

		const auto& vkd = VULKAN_HPP_DEFAULT_DISPATCHER;
		uint32_t loaderVersion = VK_API_VERSION_1_0;
		if (vkd.vkEnumerateInstanceVersion)
			vkd.vkEnumerateInstanceVersion(&loaderVersion);
		if (loaderVersion < VK_API_VERSION_1_3)
		{
			errorCode = GraphicsDeviceError::NoVulkanDriver;
			return Error("the Vulkan loader supports Vulkan {}; 1.3 is required (update the GPU driver)", FormatVulkanVersion(loaderVersion));
		}

		// --- Layers ---
		std::vector<const char*> layers;
		if (m_Specification.EnableValidation)
		{
			const std::vector<VkLayerProperties> available = EnumerateVulkan<VkLayerProperties>([&](uint32_t* count, VkLayerProperties* data) {
				return vkd.vkEnumerateInstanceLayerProperties(count, data);
			});
			const bool found = std::any_of(available.begin(), available.end(), [](const VkLayerProperties& layer) { return std::string_view(layer.layerName) == ValidationLayerName; });
			if (found)
			{
				layers.push_back(ValidationLayerName);
				m_ValidationEnabled = true;
			}
			else if (m_Specification.RequireValidation)
			{
				errorCode = GraphicsDeviceError::ValidationLayerMissing;
				return Error("{} is not installed (install the Vulkan SDK, or point VK_LAYER_PATH to the layer)", ValidationLayerName);
			}
			else
			{
				MP_CORE_WARN("Vulkan validation was requested but {} is not installed; running without it", ValidationLayerName);
			}
		}

		// --- Extensions ---
		const std::vector<VkExtensionProperties> available = EnumerateVulkan<VkExtensionProperties>([&](uint32_t* count, VkExtensionProperties* data) {
			return vkd.vkEnumerateInstanceExtensionProperties(nullptr, count, data);
		});
		std::vector<VkExtensionProperties> layerExtensions;
		if (m_ValidationEnabled)
		{
			layerExtensions = EnumerateVulkan<VkExtensionProperties>([&](uint32_t* count, VkExtensionProperties* data) {
				return vkd.vkEnumerateInstanceExtensionProperties(ValidationLayerName, count, data);
			});
		}
		const auto isAvailable = [&](std::string_view name) { return HasExtension(available, name) || HasExtension(layerExtensions, name); };
		const auto enable = [&](const char* name) {
			if (std::none_of(m_InstanceExtensions.begin(), m_InstanceExtensions.end(), [&](const char* enabled) { return std::string_view(enabled) == name; }))
				m_InstanceExtensions.push_back(name);
		};

		for (const char* extension : surfaceExtensions)
		{
			if (!isAvailable(extension))
			{
				errorCode = GraphicsDeviceError::SurfaceCreationFailed;
				return Error("the Vulkan driver does not support {}, which windows need", extension);
			}
			enable(extension);
		}

		m_DebugUtilsEnabled = isAvailable(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
		if (m_DebugUtilsEnabled)
			enable(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

		const bool portabilityEnumeration = isAvailable(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
		if (portabilityEnumeration)
			enable(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);

		if (m_ValidationEnabled && m_Specification.EnableSyncValidation)
		{
			m_SyncValidationEnabled = isAvailable(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
			if (m_SyncValidationEnabled)
				enable(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
			else
				MP_CORE_WARN("Vulkan synchronization validation was requested but {} is not available", VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
		}

		// --- Instance ---
		VkApplicationInfo application = {};
		application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
		application.pApplicationName = m_Specification.ApplicationName.c_str();
		application.applicationVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
		application.pEngineName = "Melaphyre";
		application.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
		application.apiVersion = VK_API_VERSION_1_3;

		VkDebugUtilsMessengerCreateInfoEXT messengerInfo = {};
		messengerInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
		messengerInfo.messageSeverity = static_cast<VkDebugUtilsMessageSeverityFlagsEXT>(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) |
			static_cast<VkDebugUtilsMessageSeverityFlagsEXT>(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT);
		messengerInfo.messageType = static_cast<VkDebugUtilsMessageTypeFlagsEXT>(VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT) |
			static_cast<VkDebugUtilsMessageTypeFlagsEXT>(VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) |
			static_cast<VkDebugUtilsMessageTypeFlagsEXT>(VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT);
		messengerInfo.pfnUserCallback = &ValidationMessageSink::DebugUtilsCallback;
		messengerInfo.pUserData = &m_ValidationSink;

		const VkBool32 enableSyncValidation = VK_TRUE;
		VkLayerSettingEXT syncSetting = {};
		syncSetting.pLayerName = ValidationLayerName;
		syncSetting.pSettingName = "validate_sync";
		syncSetting.type = VK_LAYER_SETTING_TYPE_BOOL32_EXT;
		syncSetting.valueCount = 1;
		syncSetting.pValues = &enableSyncValidation;

		VkLayerSettingsCreateInfoEXT layerSettings = {};
		layerSettings.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT;
		layerSettings.settingCount = 1;
		layerSettings.pSettings = &syncSetting;

		VkInstanceCreateInfo instanceInfo = {};
		instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
		instanceInfo.flags = portabilityEnumeration ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0;
		instanceInfo.pApplicationInfo = &application;
		instanceInfo.enabledLayerCount = static_cast<uint32_t>(layers.size());
		instanceInfo.ppEnabledLayerNames = layers.data();
		instanceInfo.enabledExtensionCount = static_cast<uint32_t>(m_InstanceExtensions.size());
		instanceInfo.ppEnabledExtensionNames = m_InstanceExtensions.data();
		// The messenger info in the chain also reports messages of vkCreateInstance/vkDestroyInstance.
		const void* chain = m_DebugUtilsEnabled ? &messengerInfo : nullptr;
		if (m_SyncValidationEnabled)
		{
			layerSettings.pNext = chain;
			chain = &layerSettings;
		}
		instanceInfo.pNext = chain;

		const VkResult result = vkd.vkCreateInstance(&instanceInfo, nullptr, &m_Instance);
		if (result != VK_SUCCESS)
		{
			m_Instance = VK_NULL_HANDLE;
			errorCode = ToInstanceCreationError(result);
			if (errorCode == GraphicsDeviceError::NoVulkanDriver)
				return Error("no compatible Vulkan driver was found (vkCreateInstance: {}); install or update the GPU driver", VulkanResultToString(result));
			return Error("vkCreateInstance failed: {}", VulkanResultToString(result));
		}
		VulkanLoader::InitializeInstance(m_Instance);

		if (m_DebugUtilsEnabled)
		{
			const VkResult messengerResult = vkd.vkCreateDebugUtilsMessengerEXT(m_Instance, &messengerInfo, nullptr, &m_Messenger);
			if (messengerResult != VK_SUCCESS)
			{
				m_Messenger = VK_NULL_HANDLE;
				MP_CORE_WARN("vkCreateDebugUtilsMessengerEXT failed ({}): validation messages are not captured", VulkanResultToString(messengerResult));
			}
		}

		MP_CORE_INFO("Vulkan instance created (loader {}, validation {}, synchronization validation {})", FormatVulkanVersion(loaderVersion), m_ValidationEnabled ? "on" : "off", m_SyncValidationEnabled ? "on" : "off");
		return {};
	}

	Result<void> VulkanDeviceManager::CreateDevice(VkSurfaceKHR surface, GraphicsDeviceError& errorCode)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(m_Instance != VK_NULL_HANDLE, "CreateDevice() before CreateInstance()");

		const auto& vkd = VULKAN_HPP_DEFAULT_DISPATCHER;
		m_Surface = surface;
		const bool windowed = surface != VK_NULL_HANDLE;

		const std::vector<VkPhysicalDevice> physicalDevices = EnumerateVulkan<VkPhysicalDevice>([&](uint32_t* count, VkPhysicalDevice* data) {
			return vkd.vkEnumeratePhysicalDevices(m_Instance, count, data);
		});
		if (physicalDevices.empty())
		{
			errorCode = GraphicsDeviceError::NoVulkanDriver;
			return Error("no Vulkan device was found (is a GPU driver installed?)");
		}

		std::vector<PhysicalDeviceCandidate> candidates;
		std::vector<CandidateDetails> details(physicalDevices.size());
		for (size_t index = 0; index < physicalDevices.size(); index++)
		{
			candidates.push_back(DescribePhysicalDevice(physicalDevices[index], surface, details[index]));
			const PhysicalDeviceCandidate& candidate = candidates.back();
			const PhysicalDeviceEvaluation evaluation = EvaluatePhysicalDevice(candidate, windowed);
			MP_CORE_INFO("GPU {}: {} ({}, Vulkan {}, driver 0x{:X}): {}", index, candidate.Name, GraphicsDeviceTypeToString(ToGraphicsDeviceType(candidate.Type)),
				FormatVulkanVersion(candidate.ApiVersion), details[index].Properties.driverVersion, evaluation.Suitable ? "suitable" : "rejected, " + evaluation.RejectionReason);
		}

		std::string preferred = m_Specification.PreferredDevice;
		if (std::optional<std::string> variable = Platform::GetEnv(PreferredDeviceVariable); variable && !variable->empty())
			preferred = *variable;

		const PhysicalDeviceSelection selection = SelectPhysicalDevice(candidates, windowed, preferred);
		if (!selection.Index)
		{
			errorCode = GraphicsDeviceError::NoSuitableDevice;
			return Error("none of the {} Vulkan device(s) meets the requirements (see the log for each device's reason)", candidates.size());
		}
		if (!preferred.empty() && !selection.PreferredMatched)
			MP_CORE_WARN("No suitable GPU matches the preferred device '{}' ({} or the device specification); using the best one", preferred, PreferredDeviceVariable);

		const CandidateDetails& selected = details[*selection.Index];
		m_PhysicalDevice = selected.Handle;
		m_GraphicsQueueFamily = selected.QueueFamily;
		m_PortabilitySubset = selected.PortabilitySubset;
		m_MemoryBudgetSupported = selected.MemoryBudget;
		m_Info.TimestampValidBits = selected.TimestampValidBits;

		m_Info.DeviceName = selected.Properties.deviceName;
		m_Info.Type = ToGraphicsDeviceType(selected.Properties.deviceType);
		m_Info.VendorID = selected.Properties.vendorID;
		m_Info.DeviceID = selected.Properties.deviceID;
		m_Info.ApiVersion = selected.Properties.apiVersion;
		m_Info.DriverVersion = selected.Properties.driverVersion;
		m_Info.ApiVersionText = FormatVulkanVersion(selected.Properties.apiVersion);
		m_Info.MaxTextureDimension2D = selected.Properties.limits.maxImageDimension2D;
		m_Info.ValidationEnabled = m_ValidationEnabled;
		m_Info.SyncValidationEnabled = m_SyncValidationEnabled;
		m_Info.Headless = !windowed;

		if (Result<void> created = CreateLogicalDevice(errorCode); !created)
			return created;
		if (Result<void> created = CreateNvrhiDevice(errorCode); !created)
			return created;

		MP_CORE_INFO("Using GPU '{}' ({}, Vulkan {}), {}", m_Info.DeviceName, GraphicsDeviceTypeToString(m_Info.Type), m_Info.ApiVersionText, windowed ? "windowed" : "headless");
		return {};
	}

	Result<void> VulkanDeviceManager::CreateLogicalDevice(GraphicsDeviceError& errorCode)
	{
		const auto& vkd = VULKAN_HPP_DEFAULT_DISPATCHER;

		DeviceFeatures supported;
		vkd.vkGetPhysicalDeviceFeatures2(m_PhysicalDevice, &supported.Core);

		DeviceFeatures enabled;
		enabled.Vulkan12.timelineSemaphore = VK_TRUE;
		enabled.Vulkan13.synchronization2 = VK_TRUE;
		enabled.Vulkan13.dynamicRendering = VK_TRUE;
		enabled.Vulkan13.maintenance4 = supported.Vulkan13.maintenance4;
		// DXC compiles HLSL `discard` for Vulkan 1.3 to OpDemoteToHelperInvocation (alpha-tested
		// materials, text); the feature is required by every Vulkan 1.3 implementation.
		enabled.Vulkan13.shaderDemoteToHelperInvocation = supported.Vulkan13.shaderDemoteToHelperInvocation;
		for (const auto feature : OptionalCoreFeatures)
			enabled.Core.features.*feature = supported.Core.features.*feature;
		for (const auto feature : OptionalVulkan12Features)
			enabled.Vulkan12.*feature = supported.Vulkan12.*feature;
		bool descriptorIndexing = true;
		for (const auto feature : DescriptorIndexingFeatures)
		{
			enabled.Vulkan12.*feature = supported.Vulkan12.*feature;
			descriptorIndexing = descriptorIndexing && supported.Vulkan12.*feature == VK_TRUE;
		}

		m_Info.SamplerAnisotropy = enabled.Core.features.samplerAnisotropy == VK_TRUE;
		m_Info.FillModeNonSolid = enabled.Core.features.fillModeNonSolid == VK_TRUE;
		m_Info.IndependentBlend = enabled.Core.features.independentBlend == VK_TRUE;
		m_Info.DepthBiasClamp = enabled.Core.features.depthBiasClamp == VK_TRUE;
		m_Info.ImageCubeArray = enabled.Core.features.imageCubeArray == VK_TRUE;
		m_Info.TextureCompressionBC = enabled.Core.features.textureCompressionBC == VK_TRUE;
		m_Info.MultiDrawIndirect = enabled.Core.features.multiDrawIndirect == VK_TRUE;
		m_Info.DrawIndirectCount = enabled.Vulkan12.drawIndirectCount == VK_TRUE;
		m_Info.SamplerFilterMinmax = enabled.Vulkan12.samplerFilterMinmax == VK_TRUE;
		m_Info.SamplerMirrorClampToEdge = enabled.Vulkan12.samplerMirrorClampToEdge == VK_TRUE;
		m_Info.DescriptorIndexing = descriptorIndexing;
		m_Info.ShaderDemoteToHelperInvocation = enabled.Vulkan13.shaderDemoteToHelperInvocation == VK_TRUE;

		VkPhysicalDeviceProperties properties = {};
		vkd.vkGetPhysicalDeviceProperties(m_PhysicalDevice, &properties);
		m_Info.MaxSamplerAnisotropy = m_Info.SamplerAnisotropy ? properties.limits.maxSamplerAnisotropy : 0.0f;
		m_Info.TimestampPeriod = properties.limits.timestampPeriod;
		// Optional: the profiler's "GPU memory" counter (VK_EXT_memory_budget).
		if (m_MemoryBudgetSupported)
		{
			m_DeviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
			m_Info.MemoryBudget = true;
		}

		if (m_Surface != VK_NULL_HANDLE)
			m_DeviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
		// Required whenever the implementation reports it (MoltenVK; VUID-VkDeviceCreateInfo-pProperties-04451).
		if (m_PortabilitySubset)
			m_DeviceExtensions.push_back(PortabilitySubsetExtensionName);

		const float queuePriority = 1.0f;
		VkDeviceQueueCreateInfo queueInfo = {};
		queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		queueInfo.queueFamilyIndex = m_GraphicsQueueFamily;
		queueInfo.queueCount = 1;
		queueInfo.pQueuePriorities = &queuePriority;

		VkDeviceCreateInfo deviceInfo = {};
		deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
		deviceInfo.pNext = &enabled.Core;
		deviceInfo.queueCreateInfoCount = 1;
		deviceInfo.pQueueCreateInfos = &queueInfo;
		deviceInfo.enabledExtensionCount = static_cast<uint32_t>(m_DeviceExtensions.size());
		deviceInfo.ppEnabledExtensionNames = m_DeviceExtensions.data();

		const VkResult result = vkd.vkCreateDevice(m_PhysicalDevice, &deviceInfo, nullptr, &m_Device);
		if (result != VK_SUCCESS)
		{
			m_Device = VK_NULL_HANDLE;
			errorCode = GraphicsDeviceError::DeviceCreationFailed;
			return Error("vkCreateDevice failed for '{}': {}", m_Info.DeviceName, VulkanResultToString(result));
		}
		VulkanLoader::InitializeDevice(m_Device);
		vkd.vkGetDeviceQueue(m_Device, m_GraphicsQueueFamily, 0, &m_GraphicsQueue);

		// NVRHI's host-visible buffers must land in coherent memory (§10.3): check the memory types a
		// real buffer may use.
		VkBufferCreateInfo probeInfo = {};
		probeInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
		probeInfo.size = 256;
		probeInfo.usage = static_cast<VkBufferUsageFlags>(VK_BUFFER_USAGE_TRANSFER_SRC_BIT) | static_cast<VkBufferUsageFlags>(VK_BUFFER_USAGE_TRANSFER_DST_BIT);
		probeInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		VkBuffer probe = VK_NULL_HANDLE;
		if (vkd.vkCreateBuffer(m_Device, &probeInfo, nullptr, &probe) == VK_SUCCESS)
		{
			VkMemoryRequirements requirements = {};
			vkd.vkGetBufferMemoryRequirements(m_Device, probe, &requirements);
			vkd.vkDestroyBuffer(m_Device, probe, nullptr);

			VkPhysicalDeviceMemoryProperties memory = {};
			vkd.vkGetPhysicalDeviceMemoryProperties(m_PhysicalDevice, &memory);
			m_Info.HostMemoryCoherent = IsHostMemoryCoherent(memory, requirements.memoryTypeBits);
		}
		if (!m_Info.HostMemoryCoherent)
		{
			errorCode = GraphicsDeviceError::NoSuitableDevice;
			return Error("'{}': host-visible buffer memory is not coherent; NVRHI uploads and readbacks would be unreliable", m_Info.DeviceName);
		}
		return {};
	}

	Result<void> VulkanDeviceManager::CreateNvrhiDevice(GraphicsDeviceError& errorCode)
	{
		// Brace-initialized: the Vulkan handles in DeviceDesc have no default member initializers.
		nvrhi::vulkan::DeviceDesc desc{};
		desc.errorCB = &m_ValidationSink; // mandatory: NVRHI dereferences it unconditionally
		desc.instance = m_Instance;
		desc.physicalDevice = m_PhysicalDevice;
		desc.device = m_Device;
		desc.graphicsQueue = m_GraphicsQueue;
		desc.graphicsQueueIndex = static_cast<int>(m_GraphicsQueueFamily); // the queue family index
		// NVRHI names objects and records markers only when it finds VK_EXT_debug_utils here.
		desc.instanceExtensions = m_InstanceExtensions.data();
		desc.numInstanceExtensions = m_InstanceExtensions.size();
		desc.deviceExtensions = m_DeviceExtensions.data();
		desc.numDeviceExtensions = m_DeviceExtensions.size();

		DeviceFeatures supported;
		VULKAN_HPP_DEFAULT_DISPATCHER.vkGetPhysicalDeviceFeatures2(m_PhysicalDevice, &supported.Core);
		desc.descriptorBindingUniformBufferUpdateAfterBind = supported.Vulkan12.descriptorBindingUniformBufferUpdateAfterBind == VK_TRUE;
		// Room for the GPU profiler's pass timings of a few frames in flight (each holds two timestamps).
		desc.maxTimerQueries = GpuProfiler::MaxNvrhiTimerQueries;

		try
		{
			m_NvrhiVulkanDevice = nvrhi::vulkan::createDevice(desc);
		}
		catch (const std::system_error& error)
		{
			errorCode = GraphicsDeviceError::DeviceCreationFailed;
			return Error("creating the NVRHI device failed: {}", error.what());
		}
		if (!m_NvrhiVulkanDevice)
		{
			errorCode = GraphicsDeviceError::DeviceCreationFailed;
			return Error("creating the NVRHI device failed");
		}

		if (m_ValidationEnabled)
			m_NvrhiDevice = nvrhi::validation::createValidationLayer(m_NvrhiVulkanDevice);
		else
			m_NvrhiDevice = m_NvrhiVulkanDevice;
		return {};
	}

	void VulkanDeviceManager::ReleaseNvrhiDevice()
	{
		// The validation wrapper references the device it wraps: release it first.
		m_NvrhiDevice = nullptr;
		m_NvrhiVulkanDevice = nullptr;
	}

	std::optional<GpuMemoryUsage> VulkanDeviceManager::GetMemoryUsage() const
	{
		if (!m_Info.MemoryBudget || m_PhysicalDevice == VK_NULL_HANDLE)
			return std::nullopt;
		VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {};
		budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
		VkPhysicalDeviceMemoryProperties2 properties = {};
		properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
		properties.pNext = &budget;
		VULKAN_HPP_DEFAULT_DISPATCHER.vkGetPhysicalDeviceMemoryProperties2(m_PhysicalDevice, &properties);
		GpuMemoryUsage usage;
		for (uint32_t heap = 0; heap < properties.memoryProperties.memoryHeapCount; heap++)
		{
			if ((properties.memoryProperties.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0)
				continue;
			usage.Used += budget.heapUsage[heap];
			usage.Budget += budget.heapBudget[heap];
		}
		return usage;
	}

	void VulkanDeviceManager::RecordTransferToHostBarrier(nvrhi::ICommandList* commandList) const
	{
		const VkCommandBuffer commandBuffer = commandList->getNativeObject(nvrhi::ObjectTypes::VK_CommandBuffer);
		MP_CORE_ASSERT(commandBuffer != VK_NULL_HANDLE, "RecordTransferToHostBarrier() needs an open command list");

		VkMemoryBarrier2 barrier = {};
		barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
		barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
		barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
		barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
		barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;

		VkDependencyInfo dependency = {};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &barrier;
		VULKAN_HPP_DEFAULT_DISPATCHER.vkCmdPipelineBarrier2(commandBuffer, &dependency);
	}

	void VulkanDeviceManager::SubmitDebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const char* messageIdName, const char* message) const
	{
		if (!m_DebugUtilsEnabled || m_Instance == VK_NULL_HANDLE)
			return;

		VkDebugUtilsMessengerCallbackDataEXT data = {};
		data.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CALLBACK_DATA_EXT;
		data.pMessageIdName = messageIdName;
		data.pMessage = message;
		VULKAN_HPP_DEFAULT_DISPATCHER.vkSubmitDebugUtilsMessageEXT(m_Instance, severity, types, &data);
	}

}
