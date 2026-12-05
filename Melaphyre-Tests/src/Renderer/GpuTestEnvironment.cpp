#include "Renderer/GpuTestEnvironment.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/Renderer.h"

#include <doctest/doctest.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>
#include <vector>

namespace Melaphyre::Tests {

	namespace {

		Scope<GraphicsDevice> s_Device;
		GpuAvailability s_Availability = GpuAvailability::NotProbed;
		std::string s_Status = "the GPU tests were not selected";
		bool s_Suspended = false;

		void SplitFilters(std::string_view value, std::vector<std::string_view>& filters)
		{
			while (!value.empty())
			{
				const size_t comma = value.find(',');
				filters.push_back(value.substr(0, comma));
				if (comma == std::string_view::npos)
					break;
				value.remove_prefix(comma + 1);
			}
		}

		bool IsTrueValue(std::string_view value)
		{
			return value.empty() || value == "1" || StringUtils::EqualsIgnoreCase(value, "true") || StringUtils::EqualsIgnoreCase(value, "yes") || StringUtils::EqualsIgnoreCase(value, "on");
		}

		bool CreateSharedDevice()
		{
			GraphicsDeviceError error = GraphicsDeviceError::None;
			Result<Scope<GraphicsDevice>> device = GraphicsDevice::Create(GpuTestEnvironment::GetDeviceSpecification(), nullptr, &error);
			if (!device)
			{
				const std::optional<std::string> policy = Platform::GetEnv("MP_GPU_TESTS");
				const bool required = policy && *policy == "require";
				s_Availability = IsGpuUnavailableError(error) && !required ? GpuAvailability::Skipped : GpuAvailability::Failed;
				s_Status = fmt::format("{} ({})", device.GetError(), GraphicsDeviceErrorToString(error));
				return false;
			}

			s_Device = std::move(*device);
			// The scene renderer's shared context lives as long as the device, like in the engine.
			if (Result<void> renderer = Renderer::Init(*s_Device); !renderer)
			{
				s_Availability = GpuAvailability::Failed;
				s_Status = renderer.GetError();
				return false;
			}
			const GraphicsDeviceInfo& info = s_Device->GetInfo();
			s_Availability = GpuAvailability::Available;
			s_Status = fmt::format("{} (Vulkan {}, validation {}, synchronization validation {})", info.DeviceName, info.ApiVersionText, info.ValidationEnabled ? "on" : "off", info.SyncValidationEnabled ? "on" : "off");
			return true;
		}

		bool DestroySharedDevice()
		{
			if (!s_Device)
				return true;
			Renderer::Shutdown();
			const Ref<LogBuffer>& log = Log::GetBuffer();
			const uint64_t logSequence = log ? log->GetLatestSequence() : 0;
			const uint64_t before = s_Device->GetValidationStats().GetTotal();
			const uint64_t after = GraphicsDevice::Destroy(std::move(s_Device)).GetTotal();
			if (after == before)
				return true;

			// The device is gone with its message store; its messages are still in the log.
			std::fprintf(stderr, "[GPU] the device teardown reported %llu validation message(s), usually GPU objects that were still alive (VUID-vkDestroyDevice-device-05137):\n", static_cast<unsigned long long>(after - before));
			if (log)
			{
				for (const LogEntry& entry : log->GetEntriesAfter(logSequence))
				{
					if (entry.Level >= LogLevel::Warning)
						std::fprintf(stderr, "  %s\n", entry.Message.c_str());
				}
			}
			return false;
		}

	}

	bool MatchesWildcard(std::string_view text, std::string_view pattern)
	{
		size_t textIndex = 0;
		size_t patternIndex = 0;
		size_t starPattern = std::string_view::npos;
		size_t starText = 0;
		while (textIndex < text.size())
		{
			if (patternIndex < pattern.size() && (pattern[patternIndex] == '?' || StringUtils::ToLowerASCII(pattern[patternIndex]) == StringUtils::ToLowerASCII(text[textIndex])))
			{
				textIndex++;
				patternIndex++;
			}
			else if (patternIndex < pattern.size() && pattern[patternIndex] == '*')
			{
				starPattern = patternIndex++;
				starText = textIndex;
			}
			else if (starPattern != std::string_view::npos)
			{
				patternIndex = starPattern + 1;
				textIndex = ++starText;
			}
			else
			{
				return false;
			}
		}
		while (patternIndex < pattern.size() && pattern[patternIndex] == '*')
			patternIndex++;
		return patternIndex == pattern.size();
	}

	bool MayRunGpuSuite(std::span<const std::string_view> arguments)
	{
		constexpr std::array<std::string_view, 13> listingOptions = { "list-test-cases", "ltc", "list-test-suites", "lts", "list-reporters", "lr", "help", "h", "?", "version", "v", "count", "c" };

		std::vector<std::string_view> includes;
		std::vector<std::string_view> excludes;
		for (std::string_view option : arguments)
		{
			// doctest accepts -name, --name and the --dt-name forms.
			if (option.starts_with("--"))
				option.remove_prefix(2);
			else if (option.starts_with("-"))
				option.remove_prefix(1);
			else
				continue;
			if (option.starts_with("dt-"))
				option.remove_prefix(3);

			const size_t equals = option.find('=');
			const std::string_view name = option.substr(0, equals);
			const std::string_view value = equals == std::string_view::npos ? std::string_view() : option.substr(equals + 1);
			if (std::find(listingOptions.begin(), listingOptions.end(), name) != listingOptions.end() && IsTrueValue(value))
				return false;
			if (name == "test-suite" || name == "ts")
				SplitFilters(value, includes);
			else if (name == "test-suite-exclude" || name == "tse")
				SplitFilters(value, excludes);
		}

		const auto matchesSuite = [](std::string_view filter) { return MatchesWildcard(GpuSuiteName, filter); };
		if (std::any_of(excludes.begin(), excludes.end(), matchesSuite))
			return false;
		return includes.empty() || std::any_of(includes.begin(), includes.end(), matchesSuite);
	}

	bool IsGpuUnavailableError(GraphicsDeviceError error)
	{
		return error == GraphicsDeviceError::LoaderNotFound || error == GraphicsDeviceError::NoVulkanDriver || error == GraphicsDeviceError::NoSuitableDevice;
	}

	GraphicsDeviceSpecification GpuTestEnvironment::GetDeviceSpecification()
	{
		GraphicsDeviceSpecification specification;
		specification.ApplicationName = "Melaphyre-Tests";
		specification.EnableValidation = true;
		specification.RequireValidation = true;
		specification.EnableSyncValidation = true;
		return specification;
	}

	GpuAvailability GpuTestEnvironment::Initialize()
	{
		if (s_Availability == GpuAvailability::NotProbed)
			CreateSharedDevice();
		return s_Availability;
	}

	GpuAvailability GpuTestEnvironment::GetAvailability()
	{
		return s_Availability;
	}

	const std::string& GpuTestEnvironment::GetStatus()
	{
		return s_Status;
	}

	GraphicsDevice* GpuTestEnvironment::GetDevice()
	{
		if (s_Suspended)
		{
			s_Suspended = false;
			CreateSharedDevice();
		}
		return s_Device.get();
	}

	bool GpuTestEnvironment::SuspendDevice()
	{
		if (!s_Device)
			return true;
		s_Suspended = true;
		return DestroySharedDevice();
	}

	bool GpuTestEnvironment::Shutdown()
	{
		s_Suspended = false;
		return DestroySharedDevice();
	}

	GpuTestScope::GpuTestScope()
		: m_Device(GpuTestEnvironment::GetDevice())
	{
		REQUIRE_MESSAGE(m_Device != nullptr, "no GPU device: " << GpuTestEnvironment::GetStatus());
		REQUIRE_FALSE(m_Device->IsLost());
		m_Device->TakeValidationMessages();
		m_BaselineMessages = m_Device->GetValidationStats().GetTotal();
	}

	GpuTestScope::~GpuTestScope()
	{
		if (!m_Device)
			return;

		m_Device->WaitIdle();
		m_Device->CollectGarbage();
		const uint64_t added = m_Device->GetValidationStats().GetTotal() - m_BaselineMessages;
		std::string messages;
		for (const std::string& message : m_Device->TakeValidationMessages())
			messages += "\n  " + message;
		CHECK_MESSAGE(added == m_ExpectedMessages, "validation messages: " << added << " (expected " << m_ExpectedMessages << ")" << messages);
		CHECK_FALSE(m_Device->IsLost());
	}

	nvrhi::TextureHandle CreateTestRenderTarget(GraphicsDevice& device, std::string_view name, uint32_t width, uint32_t height, nvrhi::Format format)
	{
		return device.CreateTexture(GraphicsResources::RenderTarget(name, width, height, format));
	}

}
