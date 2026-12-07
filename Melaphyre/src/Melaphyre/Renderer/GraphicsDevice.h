#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/GraphicsContext.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Renderer/GraphicsTypes.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class GpuProfiler;
	class ShaderLibrary;
	class ValidationMessageSink;
	class VulkanDeviceManager;
	class VulkanSwapchain;
	class Window;

	// The GPU: Vulkan instance and device (created by Platform/Vulkan), the NVRHI device rendering
	// code uses, the swapchain of the window (or none: headless), frames in flight, deferred release
	// of GPU resources, readback and validation statistics (Docs/Design/Renderer-RHI.md §8).
	//
	// One device exists per process (the Vulkan dispatcher is global); Engine::Initialize creates it.
	// Everything runs on the main thread. No function throws: GPU failures (device loss, out of
	// memory) mark the device lost, after which every call is a no-op and the application closes.
	//
	// Frame protocol (driven by Application through GraphicsContext):
	//   BeginFrame()   wait for the frame-in-flight slot, collect garbage, acquire a back buffer
	//   ...            record and execute command lists (offscreen work never needs a back buffer)
	//   EndFrame()     present
	//
	// Implemented by the Vulkan back end (Platform/Vulkan/VulkanGraphicsDevice.cpp), which keeps the
	// Vulkan and OS headers out of the Renderer module.
	class GraphicsDevice final : public GraphicsContext
	{
		// Restricts construction to Create(), which reports failures as errors.
		struct ConstructorKey
		{
			explicit ConstructorKey() = default;
		};
	public:
		// `window` null: headless (no surface, no swapchain, no window system). `outErrorCode`
		// (optional) receives why creation failed, so callers can tell "no GPU" from "broken setup".
		static Result<Scope<GraphicsDevice>> Create(const GraphicsDeviceSpecification& specification, Window* window, GraphicsDeviceError* outErrorCode = nullptr);

		GraphicsDevice(ConstructorKey, const GraphicsDeviceSpecification& specification, Window* window);
		~GraphicsDevice() override;

		GraphicsDevice(const GraphicsDevice&) = delete;
		GraphicsDevice& operator=(const GraphicsDevice&) = delete;

		// Destroys the device and returns the validation messages counted over its whole life,
		// including what the teardown reported (with validation on, vkDestroyDevice reports every
		// NVRHI object that is still alive).
		static ValidationMessageStats Destroy(Scope<GraphicsDevice> device);

		// The device of the process; asserts that one exists.
		static GraphicsDevice& Get();
		static bool Exists() { return s_Instance != nullptr; }

		// --- GraphicsContext ---
		bool BeginFrame() override;
		void EndFrame() override;
		void OnFramebufferResize(uint32_t width, uint32_t height) override;
		void WaitIdle() override;
		bool IsLost() const override { return m_Lost; }

		// Marks the device lost (logged once, critical). Called by RunGpuWork() when NVRHI throws.
		void MarkLost(std::string_view operation, std::string_view reason);

		// --- Rendering ---
		// The NVRHI device (its validation wrapper when validation is on). Create and execute command
		// lists through it or through ExecuteCommandList(s).
		nvrhi::IDevice* GetDevice() const { return m_Device; }
		ShaderLibrary& GetShaderLibrary() { return *m_ShaderLibrary; }
		// Submits closed command lists to the graphics queue; returns the submission ID (0 on failure).
		uint64_t ExecuteCommandList(nvrhi::ICommandList* commandList);
		uint64_t ExecuteCommandLists(std::span<nvrhi::ICommandList* const> commandLists);

		// --- Back buffer (windowed) ---
		bool IsHeadless() const { return m_Window == nullptr; }
		// A swapchain image was acquired this frame (false when headless or minimized).
		bool HasBackBuffer() const;
		// The acquired image and its framebuffer, or null. Using them marks the back buffer as
		// rendered this frame (otherwise it is cleared to black before presenting).
		nvrhi::ITexture* GetBackBuffer();
		nvrhi::IFramebuffer* GetBackBufferFramebuffer();
		nvrhi::Format GetBackBufferFormat() const;
		bool IsBackBufferSrgb() const;
		uint32_t GetBackBufferWidth() const;
		uint32_t GetBackBufferHeight() const;
		// Changes the present mode; the swapchain is recreated at the next BeginFrame().
		void SetVSync(bool enabled);
		bool IsVSync() const;
		uint64_t GetPresentCount() const;
		uint64_t GetSwapchainRecreateCount() const;

		uint64_t GetFrameIndex() const { return m_FrameIndex; }
		uint32_t GetFramesInFlight() const { return m_FramesInFlight; }

		// --- Resources ---
		// Create GPU resources; the description needs a debug name (NVRHI forwards it to the validation
		// layer and to RenderDoc). Null (logged) on failure.
		nvrhi::TextureHandle CreateTexture(const nvrhi::TextureDesc& desc);
		nvrhi::BufferHandle CreateBuffer(const nvrhi::BufferDesc& desc);
		// Uploads one whole subresource (mip level of an array slice) of a non-3D texture through a
		// transient command list. `rowPitch` is the source pitch in bytes (0: tightly packed). False
		// (logged) when the data is too small or the subresource does not exist.
		bool UploadTexture(nvrhi::ITexture* texture, std::span<const uint8_t> data, size_t rowPitch = 0, uint32_t mipLevel = 0, uint32_t arraySlice = 0);
		// Uploads bytes into a GPU buffer (not volatile, not CPU-writable) through a transient command list.
		bool UploadBuffer(nvrhi::IBuffer* buffer, std::span<const uint8_t> data, uint64_t offset = 0);
		// Copies one subresource region of a color texture to the CPU and waits for it (blocking: tests,
		// screenshots). Uncompressed, single-sample color formats only, not the back buffer. Rows are
		// tightly packed.
		std::optional<TextureReadback> ReadbackTexture(nvrhi::ITexture* texture, const nvrhi::TextureSlice& slice = {});
		// Copies `size` bytes of a buffer from `offset` to the CPU and waits for it (blocking).
		std::optional<std::vector<uint8_t>> ReadbackBuffer(nvrhi::IBuffer* buffer, uint64_t offset, uint64_t size);
		// Records the memory dependency that makes copies into staging resources visible to host reads,
		// for readbacks that poll an event query instead of waiting (the open command list's copies).
		void RecordTransferToHostBarrier(nvrhi::ICommandList* commandList);

		// --- Diagnostics ---
		const GraphicsDeviceInfo& GetInfo() const;
		// Times passes for the profiler (Docs/Design/Profiler.md §5); every submission and frame goes through it.
		GpuProfiler& GetGpuProfiler() { return *m_GpuProfiler; }
		// Device memory the process uses and may use (bytes, over the device-local heaps), when the device
		// reports it (GraphicsDeviceInfo::MemoryBudget).
		std::optional<GpuMemoryUsage> GetMemoryUsage() const;
		ValidationMessageStats GetValidationStats() const;
		// The counted validation messages since the last call (at most 64, oldest first).
		std::vector<std::string> TakeValidationMessages();
		// Releases resources whose command lists finished (also done by every BeginFrame()).
		void CollectGarbage();
		// The Vulkan back end (Platform/Vulkan; tests and back-end utilities).
		VulkanDeviceManager& GetDeviceManager() { return *m_DeviceManager; }
	private:
		Result<void> Initialize(GraphicsDeviceError& errorCode);
		void CheckDeviceRemoved();
	private:
		GraphicsDeviceSpecification m_Specification;
		Window* m_Window = nullptr;
		uint32_t m_FramesInFlight = 2;

		// Destroyed explicitly in the destructor, in the order Vulkan and NVRHI require (§8.3).
		Ref<ValidationMessageSink> m_ValidationSink; // shared with Destroy(), which reads it afterwards
		Scope<VulkanDeviceManager> m_DeviceManager;
		Scope<VulkanSwapchain> m_Swapchain;
		Scope<ShaderLibrary> m_ShaderLibrary;
		nvrhi::IDevice* m_Device = nullptr; // owned by m_DeviceManager
		Scope<GpuProfiler> m_GpuProfiler;
		std::vector<nvrhi::EventQueryHandle> m_FrameQueries;
		nvrhi::CommandListHandle m_UtilityCommandList;

		uint64_t m_FrameIndex = 0;
		bool m_FrameActive = false;
		bool m_Lost = false;

		static GraphicsDevice* s_Instance;
	};

}
