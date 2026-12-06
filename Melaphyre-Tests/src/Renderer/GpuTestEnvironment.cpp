#include "Renderer/GpuTestEnvironment.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/Renderer.h"

#include <doctest/doctest.h>
#include <spdlog/fmt/fmt.h>

#include <cstdio>
#include <optional>

namespace Melaphyre::Tests {

	namespace {

		Scope<GraphicsDevice> s_Device;
		GpuAvailability s_Availability = GpuAvailability::NotProbed;
		std::string s_Status = "the GPU tests were not selected";
		bool s_Suspended = false;

		// Creates and destroys a device without the validation layer: GraphicsDeviceError::None when the
		// machine has a usable GPU.
		GraphicsDeviceError ProbeWithoutValidation()
		{
			GraphicsDeviceSpecification specification = GpuTestEnvironment::GetDeviceSpecification();
			specification.EnableValidation = false;
			specification.RequireValidation = false;
			specification.EnableSyncValidation = false;
			GraphicsDeviceError error = GraphicsDeviceError::None;
			Result<Scope<GraphicsDevice>> probe = GraphicsDevice::Create(specification, nullptr, &error);
			if (!probe)
				return error;
			GraphicsDevice::Destroy(std::move(*probe));
			return GraphicsDeviceError::None;
		}

		bool CreateSharedDevice()
		{
			GraphicsDeviceError error = GraphicsDeviceError::None;
			Result<Scope<GraphicsDevice>> device = GraphicsDevice::Create(GpuTestEnvironment::GetDeviceSpecification(), nullptr, &error);
			if (!device)
			{
				const std::optional<std::string> policy = Platform::GetEnv("MP_GPU_TESTS");
				const bool required = policy && *policy == "require";
				std::optional<GraphicsDeviceError> withoutValidation;
				if (error == GraphicsDeviceError::ValidationLayerMissing)
					withoutValidation = ProbeWithoutValidation();
				s_Availability = ClassifyDeviceFailure(error, withoutValidation, required);
				s_Status = fmt::format("{} ({})", device.GetError(), GraphicsDeviceErrorToString(error));
				if (withoutValidation && IsGpuUnavailableError(*withoutValidation))
					s_Status += fmt::format("; without validation too: {}", GraphicsDeviceErrorToString(*withoutValidation));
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

	bool MayRunGpuSuite(std::span<const std::string_view> arguments)
	{
		return MayRunSuite(arguments, GpuSuiteName);
	}

	bool IsGpuUnavailableError(GraphicsDeviceError error)
	{
		return error == GraphicsDeviceError::LoaderNotFound || error == GraphicsDeviceError::NoVulkanDriver || error == GraphicsDeviceError::NoSuitableDevice;
	}

	GpuAvailability ClassifyDeviceFailure(GraphicsDeviceError error, std::optional<GraphicsDeviceError> withoutValidation, bool required)
	{
		const bool noGpuAnyway = error == GraphicsDeviceError::ValidationLayerMissing && withoutValidation && IsGpuUnavailableError(*withoutValidation);
		const GraphicsDeviceError cause = noGpuAnyway ? *withoutValidation : error;
		return IsGpuUnavailableError(cause) && !required ? GpuAvailability::Skipped : GpuAvailability::Failed;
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
