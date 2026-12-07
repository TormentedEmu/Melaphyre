// GraphicsDevice (Melaphyre/Renderer/GraphicsDevice.h) on the Vulkan back end.

#include "mppch.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"

#include "Melaphyre/Core/Window.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GpuProfiler.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"
#include "Melaphyre/Renderer/ShaderTable.h"
#include "Platform/Vulkan/VulkanDeviceManager.h"
#include "Platform/Vulkan/VulkanSwapchain.h"
#include "Platform/Vulkan/VulkanValidation.h"

namespace Melaphyre {

	GraphicsDevice* GraphicsDevice::s_Instance = nullptr;

	namespace {

		constexpr uint32_t MinFramesInFlight = 1;
		constexpr uint32_t MaxFramesInFlight = 3;

		// Size in bytes of one subresource of a non-3D texture as an upload source with `rowPitch`
		// (0: tightly packed). Zero when the pitch is too small for a row.
		size_t GetUploadSize(const nvrhi::TextureDesc& desc, uint32_t mipLevel, size_t rowPitch, size_t& tightRowPitch)
		{
			const nvrhi::FormatInfo& info = nvrhi::getFormatInfo(desc.format);
			const uint32_t width = std::max(1u, desc.width >> mipLevel);
			const uint32_t height = std::max(1u, desc.height >> mipLevel);
			const size_t blocksX = (width + info.blockSize - 1) / info.blockSize;
			const size_t blocksY = (height + info.blockSize - 1) / info.blockSize;
			tightRowPitch = blocksX * info.bytesPerBlock;
			const size_t pitch = rowPitch == 0 ? tightRowPitch : rowPitch;
			if (pitch < tightRowPitch)
				return 0;
			return pitch * (blocksY - 1) + tightRowPitch;
		}

	}

	Result<Scope<GraphicsDevice>> GraphicsDevice::Create(const GraphicsDeviceSpecification& specification, Window* window, GraphicsDeviceError* outErrorCode)
	{
		MP_PROFILE_FUNCTION();

		if (outErrorCode)
			*outErrorCode = GraphicsDeviceError::None;
		if (s_Instance)
		{
			if (outErrorCode)
				*outErrorCode = GraphicsDeviceError::DeviceAlreadyExists;
			return Error("a graphics device already exists (one per process: the Vulkan dispatcher is global)");
		}

		Scope<GraphicsDevice> device = CreateScope<GraphicsDevice>(ConstructorKey(), specification, window);
		GraphicsDeviceError errorCode = GraphicsDeviceError::None;
		if (Result<void> initialized = device->Initialize(errorCode); !initialized)
		{
			if (outErrorCode)
				*outErrorCode = errorCode == GraphicsDeviceError::None ? GraphicsDeviceError::DeviceCreationFailed : errorCode;
			return Error(initialized.GetError());
		}

		s_Instance = device.get();
		return device;
	}

	GraphicsDevice::GraphicsDevice(ConstructorKey, const GraphicsDeviceSpecification& specification, Window* window)
		: m_Specification(specification), m_Window(window), m_FramesInFlight(std::clamp(specification.FramesInFlight, MinFramesInFlight, MaxFramesInFlight))
	{
	}

	GraphicsDevice::~GraphicsDevice()
	{
		MP_PROFILE_FUNCTION();

		// Shutdown order (§8.3): idle GPU, then every NVRHI object, then the NVRHI device, then the
		// Vulkan objects; the validation sink last, so it hears about leaks.
		if (m_Device)
		{
			RunGpuWork(*this, "GraphicsDevice shutdown", [&]() {
				m_Device->waitForIdle();
			});
		}
		if (m_GpuProfiler)
		{
			RunGpuWork(*this, "GraphicsDevice shutdown", [&]() {
				m_GpuProfiler->ResolveIdle();
			});
			m_GpuProfiler.reset();
		}
		m_ShaderLibrary.reset();
		m_UtilityCommandList = nullptr;
		m_FrameQueries.clear();
		if (m_Swapchain)
			m_Swapchain->ReleaseNvrhiResources();
		if (m_Device)
		{
			RunGpuWork(*this, "GraphicsDevice shutdown", [&]() {
				m_Device->runGarbageCollection();
			});
		}
		m_Device = nullptr;
		if (m_DeviceManager)
			m_DeviceManager->ReleaseNvrhiDevice();
		m_Swapchain.reset();
		const bool validationEnabled = m_DeviceManager && m_DeviceManager->GetInfo().ValidationEnabled;
		m_DeviceManager.reset();

		if (m_ValidationSink && validationEnabled)
		{
			const ValidationMessageStats stats = m_ValidationSink->GetStats();
			// Loader warnings describe the machine, not the engine: mentioned, never a failure.
			const std::string loaderNote = stats.LoaderMessages == 0 ? std::string() : fmt::format(" (and {} Vulkan loader warning(s) about this machine's Vulkan setup, logged above)", stats.LoaderMessages);
			if (stats.GetTotal() == 0)
				MP_CORE_INFO("Graphics validation: 0 messages{}", loaderNote);
			else
				MP_CORE_ERROR("Graphics validation: {} message(s) ({} Vulkan, {} NVRHI){}", stats.GetTotal(), stats.VulkanMessages, stats.NvrhiMessages, loaderNote);
		}
		m_ValidationSink.reset();

		if (s_Instance == this)
			s_Instance = nullptr;
	}

	ValidationMessageStats GraphicsDevice::Destroy(Scope<GraphicsDevice> device)
	{
		if (!device)
			return {};
		const Ref<ValidationMessageSink> sink = device->m_ValidationSink;
		device.reset();
		return sink ? sink->GetStats() : ValidationMessageStats();
	}

	GraphicsDevice& GraphicsDevice::Get()
	{
		MP_CORE_ASSERT(s_Instance, "No GraphicsDevice exists");
		return *s_Instance;
	}

	Result<void> GraphicsDevice::Initialize(GraphicsDeviceError& errorCode)
	{
		MP_PROFILE_FUNCTION();

		m_ValidationSink = CreateRef<ValidationMessageSink>();
		m_DeviceManager = CreateScope<VulkanDeviceManager>(m_Specification, *m_ValidationSink);

		std::vector<const char*> surfaceExtensions;
		if (m_Window)
		{
			if (Result<void> loaded = VulkanLoader::Load(); !loaded)
			{
				errorCode = GraphicsDeviceError::LoaderNotFound;
				return Error("{}; is a Vulkan driver installed?", loaded.GetError());
			}
			Result<std::vector<const char*>> extensions = VulkanSwapchain::GetRequiredInstanceExtensions();
			if (!extensions)
			{
				errorCode = GraphicsDeviceError::SurfaceCreationFailed;
				return Error(extensions.GetError());
			}
			surfaceExtensions = std::move(*extensions);
		}

		if (Result<void> created = m_DeviceManager->CreateInstance(surfaceExtensions, errorCode); !created)
			return created;

		VkSurfaceKHR surface = VK_NULL_HANDLE;
		if (m_Window)
		{
			m_Swapchain = CreateScope<VulkanSwapchain>(*m_DeviceManager, *m_Window, m_Specification.VSync, m_FramesInFlight);
			if (Result<void> created = m_Swapchain->CreateSurface(); !created)
			{
				errorCode = GraphicsDeviceError::SurfaceCreationFailed;
				return created;
			}
			surface = m_Swapchain->GetSurface();
		}

		if (Result<void> created = m_DeviceManager->CreateDevice(surface, errorCode); !created)
			return created;
		m_Device = m_DeviceManager->GetNvrhiDevice();

		Result<void> swapchainCreated;
		const bool completed = RunGpuWork(*this, "GraphicsDevice::Initialize", [&]() {
			for (uint32_t slot = 0; slot < m_FramesInFlight; slot++)
				m_FrameQueries.push_back(m_Device->createEventQuery());
			m_UtilityCommandList = m_Device->createCommandList();
			if (m_Swapchain)
				swapchainCreated = m_Swapchain->Initialize();
		});
		const bool queriesCreated = std::all_of(m_FrameQueries.begin(), m_FrameQueries.end(), [](const nvrhi::EventQueryHandle& query) { return query != nullptr; });
		if (!completed || !queriesCreated || !m_UtilityCommandList)
		{
			errorCode = GraphicsDeviceError::DeviceCreationFailed;
			return Error("cannot create the frame synchronization objects on '{}'", m_DeviceManager->GetInfo().DeviceName);
		}
		if (!swapchainCreated)
		{
			errorCode = GraphicsDeviceError::SwapchainCreationFailed;
			return Error("cannot create the swapchain: {}", swapchainCreated.GetError());
		}

		const GraphicsDeviceInfo& info = m_DeviceManager->GetInfo();
		m_GpuProfiler = CreateScope<GpuProfiler>(m_Device, GpuTimestampSupport{ info.DeviceName, info.TimestampValidBits, info.TimestampPeriod });

		m_ShaderLibrary = CreateScope<ShaderLibrary>(*this, std::vector<std::span<const ShaderTableEntry>>{ GetEngineShaderTable() });
#if defined(MP_DEBUG)
		if (Result<void> valid = ShaderLibrary::ValidateTable(GetEngineShaderTable()); !valid)
			MP_CORE_ERROR("The embedded engine shader table is invalid: {}", valid.GetError());
#endif
		return {};
	}

	bool GraphicsDevice::BeginFrame()
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(!m_FrameActive, "GraphicsDevice::BeginFrame() called twice without EndFrame()");

		CheckDeviceRemoved();
		if (m_Lost)
			return false;

		const uint32_t slot = static_cast<uint32_t>(m_FrameIndex % m_FramesInFlight);
		SwapchainStatus status = SwapchainStatus::NoImage;
		const bool completed = RunGpuWork(*this, "GraphicsDevice::BeginFrame", [&]() {
			// CPU throttle: the frame that used this slot FramesInFlight frames ago is finished.
			{
				MP_PROFILE_SCOPE_CATEGORY("Wait for GPU", Wait);
				m_Device->waitEventQuery(m_FrameQueries[slot]);
			}
			m_Device->resetEventQuery(m_FrameQueries[slot]);
			m_Device->runGarbageCollection();
			// Pass timings of earlier frames that the GPU has finished (never waits).
			m_GpuProfiler->Resolve();
			if (m_Swapchain)
			{
				MP_PROFILE_SCOPE_CATEGORY("Acquire Image", Wait);
				status = m_Swapchain->Acquire(slot);
			}
		});
		if (status == SwapchainStatus::DeviceLost)
			MarkLost("GraphicsDevice::BeginFrame", "acquiring a swapchain image failed");

		m_FrameActive = completed && !m_Lost;
		return !m_Lost;
	}

	void GraphicsDevice::EndFrame()
	{
		MP_PROFILE_FUNCTION();

		if (!m_FrameActive)
			return;
		m_FrameActive = false;

		const uint32_t slot = static_cast<uint32_t>(m_FrameIndex % m_FramesInFlight);
		SwapchainStatus status = SwapchainStatus::NoImage;
		RunGpuWork(*this, "GraphicsDevice::EndFrame", [&]() {
			if (m_Swapchain)
			{
				MP_PROFILE_SCOPE_CATEGORY("Present", Wait);
				status = m_Swapchain->Present();
			}
			m_Device->setEventQuery(m_FrameQueries[slot], nvrhi::CommandQueue::Graphics);
		});
		if (status == SwapchainStatus::DeviceLost)
			MarkLost("GraphicsDevice::EndFrame", "presenting failed");

		m_FrameIndex++;
		CheckDeviceRemoved();
	}

	void GraphicsDevice::OnFramebufferResize([[maybe_unused]] uint32_t width, [[maybe_unused]] uint32_t height)
	{
		// The swapchain re-reads the window's framebuffer size at the next acquire (events may lag).
		if (m_Swapchain)
			m_Swapchain->MarkOutOfDate();
	}

	void GraphicsDevice::WaitIdle()
	{
		MP_PROFILE_FUNCTION();

		bool idle = true;
		RunGpuWork(*this, "GraphicsDevice::WaitIdle", [&]() {
			idle = m_Device->waitForIdle();
			if (idle)
			{
				m_Device->runGarbageCollection();
				m_GpuProfiler->ResolveIdle();
			}
		});
		if (!idle)
			MarkLost("GraphicsDevice::WaitIdle", "vkDeviceWaitIdle reported a lost device");
		CheckDeviceRemoved();
	}

	void GraphicsDevice::MarkLost(std::string_view operation, std::string_view reason)
	{
		if (m_Lost)
			return;
		m_Lost = true;
		MP_CORE_CRITICAL("GPU failure in {}: {}. The graphics device is lost; rendering stops and the application closes", operation, reason);
		// No pass timing in flight will come back.
		if (m_GpuProfiler)
			m_GpuProfiler->Abandon();
	}

	uint64_t GraphicsDevice::ExecuteCommandList(nvrhi::ICommandList* commandList)
	{
		return ExecuteCommandLists(std::span<nvrhi::ICommandList* const>(&commandList, 1));
	}

	uint64_t GraphicsDevice::ExecuteCommandLists(std::span<nvrhi::ICommandList* const> commandLists)
	{
		MP_PROFILE_FUNCTION();

		uint64_t submission = 0;
		RunGpuWork(*this, "GraphicsDevice::ExecuteCommandLists", [&]() {
			submission = m_Device->executeCommandLists(commandLists.data(), commandLists.size());
			m_GpuProfiler->OnExecuted(commandLists);
		});
		CheckDeviceRemoved();
		return submission;
	}

	bool GraphicsDevice::HasBackBuffer() const
	{
		return m_Swapchain && m_Swapchain->HasAcquiredImage();
	}

	nvrhi::ITexture* GraphicsDevice::GetBackBuffer()
	{
		return m_Swapchain ? m_Swapchain->GetCurrentImage() : nullptr;
	}

	nvrhi::IFramebuffer* GraphicsDevice::GetBackBufferFramebuffer()
	{
		return m_Swapchain ? m_Swapchain->GetCurrentFramebuffer() : nullptr;
	}

	nvrhi::Format GraphicsDevice::GetBackBufferFormat() const
	{
		return m_Swapchain ? m_Swapchain->GetFormat() : nvrhi::Format::UNKNOWN;
	}

	bool GraphicsDevice::IsBackBufferSrgb() const
	{
		return m_Swapchain && m_Swapchain->IsSrgbFormat();
	}

	uint32_t GraphicsDevice::GetBackBufferWidth() const
	{
		return m_Swapchain ? m_Swapchain->GetWidth() : 0;
	}

	uint32_t GraphicsDevice::GetBackBufferHeight() const
	{
		return m_Swapchain ? m_Swapchain->GetHeight() : 0;
	}

	void GraphicsDevice::SetVSync(bool enabled)
	{
		m_Specification.VSync = enabled;
		if (m_Swapchain)
			m_Swapchain->SetVSync(enabled);
	}

	bool GraphicsDevice::IsVSync() const
	{
		return m_Specification.VSync;
	}

	uint64_t GraphicsDevice::GetPresentCount() const
	{
		return m_Swapchain ? m_Swapchain->GetPresentCount() : 0;
	}

	uint64_t GraphicsDevice::GetSwapchainRecreateCount() const
	{
		return m_Swapchain ? m_Swapchain->GetRecreateCount() : 0;
	}

	nvrhi::TextureHandle GraphicsDevice::CreateTexture(const nvrhi::TextureDesc& desc)
	{
		MP_CORE_ASSERT(!desc.debugName.empty(), "GPU textures need a debug name");

		nvrhi::TextureHandle texture;
		RunGpuWork(*this, "GraphicsDevice::CreateTexture", [&]() {
			texture = m_Device->createTexture(desc);
		});
		if (!texture)
			MP_CORE_ERROR("Cannot create the texture '{}' ({}x{}, {}, {} mip(s))", desc.debugName, desc.width, desc.height, nvrhi::getFormatInfo(desc.format).name, desc.mipLevels);
		return texture;
	}

	nvrhi::BufferHandle GraphicsDevice::CreateBuffer(const nvrhi::BufferDesc& desc)
	{
		MP_CORE_ASSERT(!desc.debugName.empty(), "GPU buffers need a debug name");

		nvrhi::BufferHandle buffer;
		RunGpuWork(*this, "GraphicsDevice::CreateBuffer", [&]() {
			buffer = m_Device->createBuffer(desc);
		});
		if (!buffer)
			MP_CORE_ERROR("Cannot create the buffer '{}' ({} bytes)", desc.debugName, desc.byteSize);
		return buffer;
	}

	bool GraphicsDevice::UploadTexture(nvrhi::ITexture* texture, std::span<const uint8_t> data, size_t rowPitch, uint32_t mipLevel, uint32_t arraySlice)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(texture, "UploadTexture() needs a texture");

		const nvrhi::TextureDesc& desc = texture->getDesc();
		if (desc.dimension == nvrhi::TextureDimension::Texture3D)
		{
			MP_CORE_ERROR("UploadTexture('{}'): 3D textures are uploaded with ICommandList::writeTexture", desc.debugName);
			return false;
		}
		if (mipLevel >= desc.mipLevels || arraySlice >= desc.arraySize)
		{
			MP_CORE_ERROR("UploadTexture('{}'): mip {} / slice {} does not exist ({} mip(s), {} slice(s))", desc.debugName, mipLevel, arraySlice, desc.mipLevels, desc.arraySize);
			return false;
		}
		size_t tightRowPitch = 0;
		const size_t required = GetUploadSize(desc, mipLevel, rowPitch, tightRowPitch);
		if (required == 0 || data.size() < required)
		{
			MP_CORE_ERROR("UploadTexture('{}'): {} bytes with a row pitch of {} are too few for mip {} (needs {} bytes, rows of at least {})", desc.debugName, data.size(), rowPitch, mipLevel, required, tightRowPitch);
			return false;
		}

		bool uploaded = false;
		RunGpuWork(*this, "GraphicsDevice::UploadTexture", [&]() {
			nvrhi::CommandListHandle commandList = m_Device->createCommandList();
			if (!commandList)
				return;
			commandList->open();
			commandList->writeTexture(texture, arraySlice, mipLevel, data.data(), rowPitch == 0 ? tightRowPitch : rowPitch);
			commandList->close();
			uploaded = m_Device->executeCommandList(commandList) != 0;
		});
		CheckDeviceRemoved();
		if (!uploaded)
			MP_CORE_ERROR("UploadTexture('{}') failed", desc.debugName);
		return uploaded;
	}

	bool GraphicsDevice::UploadBuffer(nvrhi::IBuffer* buffer, std::span<const uint8_t> data, uint64_t offset)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(buffer, "UploadBuffer() needs a buffer");

		const nvrhi::BufferDesc& desc = buffer->getDesc();
		if (desc.isVolatile || desc.cpuAccess != nvrhi::CpuAccessMode::None)
		{
			MP_CORE_ERROR("UploadBuffer('{}'): volatile and CPU-accessible buffers are written directly, not uploaded", desc.debugName);
			return false;
		}
		if (offset > desc.byteSize || data.size() > desc.byteSize - offset)
		{
			MP_CORE_ERROR("UploadBuffer('{}'): {} bytes at offset {} exceed the buffer size {}", desc.debugName, data.size(), offset, desc.byteSize);
			return false;
		}
		if (data.empty())
			return true;

		bool uploaded = false;
		RunGpuWork(*this, "GraphicsDevice::UploadBuffer", [&]() {
			nvrhi::CommandListHandle commandList = m_Device->createCommandList();
			if (!commandList)
				return;

			// NVRHI writes small uploads with vkCmdUpdateBuffer rounded up to whole 32-bit words: it would
			// read past `data` and overwrite up to 3 bytes after the range. Such uploads are copied from
			// a staging buffer instead.
			nvrhi::BufferHandle staging;
			if (data.size() % sizeof(uint32_t) != 0)
			{
				nvrhi::BufferDesc stagingDesc;
				stagingDesc.setByteSize(data.size()).setCpuAccess(nvrhi::CpuAccessMode::Write).setDebugName(fmt::format("Upload to {}", desc.debugName)).enableAutomaticStateTracking(nvrhi::ResourceStates::CopySource);
				staging = m_Device->createBuffer(stagingDesc);
				void* mapped = staging ? m_Device->mapBuffer(staging, nvrhi::CpuAccessMode::Write) : nullptr;
				if (!mapped)
					return;
				std::memcpy(mapped, data.data(), data.size());
				m_Device->unmapBuffer(staging);
			}

			commandList->open();
			if (staging)
				commandList->copyBuffer(buffer, offset, staging, 0, data.size());
			else
				commandList->writeBuffer(buffer, data.data(), data.size(), offset);
			commandList->close();
			uploaded = m_Device->executeCommandList(commandList) != 0;
		});
		CheckDeviceRemoved();
		if (!uploaded)
			MP_CORE_ERROR("UploadBuffer('{}') failed", desc.debugName);
		return uploaded;
	}

	std::optional<TextureReadback> GraphicsDevice::ReadbackTexture(nvrhi::ITexture* texture, const nvrhi::TextureSlice& slice)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(texture, "ReadbackTexture() needs a texture");

		const nvrhi::TextureDesc& desc = texture->getDesc();
		if (m_Swapchain && m_Swapchain->IsSwapchainImage(texture))
		{
			MP_CORE_ERROR("ReadbackTexture('{}'): the back buffer cannot be read back; render into a texture and read that", desc.debugName);
			return std::nullopt;
		}
		const nvrhi::FormatInfo& info = nvrhi::getFormatInfo(desc.format);
		if (info.hasDepth || info.hasStencil || info.blockSize != 1 || desc.sampleCount != 1)
		{
			MP_CORE_ERROR("ReadbackTexture('{}'): {} with {} sample(s) cannot be read back (uncompressed single-sample color formats only)", desc.debugName, info.name, desc.sampleCount);
			return std::nullopt;
		}
		const nvrhi::TextureSlice resolved = slice.resolve(desc);
		const uint32_t mipWidth = std::max(1u, desc.width >> resolved.mipLevel);
		const uint32_t mipHeight = std::max(1u, desc.height >> resolved.mipLevel);
		if (resolved.mipLevel >= desc.mipLevels || resolved.arraySlice >= desc.arraySize || resolved.width == 0 || resolved.height == 0 ||
			resolved.x + resolved.width > mipWidth || resolved.y + resolved.height > mipHeight)
		{
			MP_CORE_ERROR("ReadbackTexture('{}'): the region is outside the texture", desc.debugName);
			return std::nullopt;
		}

		std::optional<TextureReadback> readback;
		RunGpuWork(*this, "GraphicsDevice::ReadbackTexture", [&]() {
			nvrhi::TextureDesc stagingDesc;
			stagingDesc.setWidth(resolved.width).setHeight(resolved.height).setFormat(desc.format).setDebugName(fmt::format("Readback of {}", desc.debugName));
			nvrhi::StagingTextureHandle staging = m_Device->createStagingTexture(stagingDesc, nvrhi::CpuAccessMode::Read);
			if (!staging)
				return;

			m_UtilityCommandList->open();
			m_UtilityCommandList->copyTexture(staging, nvrhi::TextureSlice(), texture, resolved);
			m_DeviceManager->RecordTransferToHostBarrier(m_UtilityCommandList);
			m_UtilityCommandList->close();
			m_Device->executeCommandList(m_UtilityCommandList);

			// Waits for the copy.
			size_t mappedRowPitch = 0;
			const auto* mapped = static_cast<const uint8_t*>(m_Device->mapStagingTexture(staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &mappedRowPitch));
			if (!mapped)
				return;

			TextureReadback result;
			result.Width = resolved.width;
			result.Height = resolved.height;
			result.Format = desc.format;
			result.RowPitch = static_cast<size_t>(resolved.width) * info.bytesPerBlock;
			result.Pixels.resize(result.RowPitch * result.Height);
			for (uint32_t row = 0; row < result.Height; row++)
				std::memcpy(result.Pixels.data() + row * result.RowPitch, mapped + row * mappedRowPitch, result.RowPitch);
			m_Device->unmapStagingTexture(staging);
			readback = std::move(result);
		});
		CheckDeviceRemoved();
		if (!readback)
			MP_CORE_ERROR("ReadbackTexture('{}') failed", desc.debugName);
		return readback;
	}

	std::optional<std::vector<uint8_t>> GraphicsDevice::ReadbackBuffer(nvrhi::IBuffer* buffer, uint64_t offset, uint64_t size)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(buffer, "ReadbackBuffer() needs a buffer");

		const nvrhi::BufferDesc& desc = buffer->getDesc();
		if (size == 0 || offset > desc.byteSize || size > desc.byteSize - offset)
		{
			MP_CORE_ERROR("ReadbackBuffer('{}'): {} bytes at offset {} are outside the buffer ({} bytes)", desc.debugName, size, offset, desc.byteSize);
			return std::nullopt;
		}

		std::optional<std::vector<uint8_t>> readback;
		RunGpuWork(*this, "GraphicsDevice::ReadbackBuffer", [&]() {
			nvrhi::BufferDesc stagingDesc;
			stagingDesc.setByteSize(size).setCpuAccess(nvrhi::CpuAccessMode::Read).setDebugName(fmt::format("Readback of {}", desc.debugName)).enableAutomaticStateTracking(nvrhi::ResourceStates::CopyDest);
			nvrhi::BufferHandle staging = m_Device->createBuffer(stagingDesc);
			if (!staging)
				return;

			m_UtilityCommandList->open();
			m_UtilityCommandList->copyBuffer(staging, 0, buffer, offset, size);
			m_DeviceManager->RecordTransferToHostBarrier(m_UtilityCommandList);
			m_UtilityCommandList->close();
			m_Device->executeCommandList(m_UtilityCommandList);

			// Waits for the copy.
			const auto* mapped = static_cast<const uint8_t*>(m_Device->mapBuffer(staging, nvrhi::CpuAccessMode::Read));
			if (!mapped)
				return;
			readback = std::vector<uint8_t>(mapped, mapped + size);
			m_Device->unmapBuffer(staging);
		});
		CheckDeviceRemoved();
		if (!readback)
			MP_CORE_ERROR("ReadbackBuffer('{}') failed", desc.debugName);
		return readback;
	}

	void GraphicsDevice::RecordTransferToHostBarrier(nvrhi::ICommandList* commandList)
	{
		MP_CORE_ASSERT(commandList, "RecordTransferToHostBarrier() needs an open command list");
		RunGpuWork(*this, "GraphicsDevice::RecordTransferToHostBarrier", [&]() {
			// NVRHI has no host barrier; flush its pending barriers so the copy is recorded first.
			commandList->commitBarriers();
			m_DeviceManager->RecordTransferToHostBarrier(commandList);
		});
	}

	const GraphicsDeviceInfo& GraphicsDevice::GetInfo() const
	{
		return m_DeviceManager->GetInfo();
	}

	std::optional<GpuMemoryUsage> GraphicsDevice::GetMemoryUsage() const
	{
		if (m_Lost)
			return std::nullopt;
		return m_DeviceManager->GetMemoryUsage();
	}

	ValidationMessageStats GraphicsDevice::GetValidationStats() const
	{
		return m_ValidationSink->GetStats();
	}

	std::vector<std::string> GraphicsDevice::TakeValidationMessages()
	{
		return m_ValidationSink->TakeMessages();
	}

	void GraphicsDevice::CollectGarbage()
	{
		RunGpuWork(*this, "GraphicsDevice::CollectGarbage", [&]() {
			m_Device->runGarbageCollection();
		});
	}

	void GraphicsDevice::CheckDeviceRemoved()
	{
		if (!m_Lost && m_ValidationSink && m_ValidationSink->IsDeviceRemovedReported())
			MarkLost("vkQueueSubmit", "the device was removed (VK_ERROR_DEVICE_LOST)");
	}

}
