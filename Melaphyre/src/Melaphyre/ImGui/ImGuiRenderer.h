#pragma once

#include <imgui.h>
#include <nvrhi/nvrhi.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class GraphicsDevice;

	// The push constants of the ImGui shaders: clip position = framebuffer position * Scale + Translate.
	struct ImGuiProjection
	{
		float Scale[2] = { 0.0f, 0.0f };
		float Translate[2] = { 0.0f, 0.0f };
	};

	// Maps DisplayPos to clip (-1, +1) and DisplayPos + DisplaySize to (+1, -1): NVRHI flips the
	// viewport, so clip +Y is the top of the framebuffer.
	ImGuiProjection ComputeImGuiProjection(ImVec2 displayPos, ImVec2 displaySize);

	// A scissor rectangle in framebuffer pixels (min inclusive, max exclusive).
	struct ImGuiScissor
	{
		int32_t MinX = 0;
		int32_t MinY = 0;
		int32_t MaxX = 0;
		int32_t MaxY = 0;
	};

	// Converts an ImGui clip rectangle (display coordinates) to framebuffer pixels, clamped to the
	// actual framebuffer (the display size may lag a resize). Empty when nothing would be drawn.
	std::optional<ImGuiScissor> ComputeImGuiScissor(const ImVec4& clipRect, ImVec2 clipOffset, ImVec2 clipScale, uint32_t framebufferWidth, uint32_t framebufferHeight);

	struct ImGuiRendererStats
	{
		uint64_t TexturesCreated = 0;
		uint64_t TexturesUpdated = 0;
		uint64_t TexturesDestroyed = 0;
		uint64_t DrawCalls = 0;           // in the last RenderDrawData()
		uint64_t UnknownTextureDraws = 0; // draws skipped because their texture was not registered
	};

	// The state standard and user draw callbacks see through ImGuiPlatformIO::Renderer_RenderState
	// while RenderDrawData() runs.
	struct ImGuiRenderState
	{
		nvrhi::ICommandList* CommandList = nullptr;
		nvrhi::IFramebuffer* Framebuffer = nullptr;
		bool NearestSampling = false;
		uint32_t ResetCount = 0;
	};

	// Dear ImGui renderer backend on NVRHI (Docs/Design/Renderer-RHI.md §15), implementing the 1.92+
	// texture protocol (ImGuiBackendFlags_RendererHasTextures: ImGui asks the backend to create,
	// update and destroy its textures) and large meshes (ImGuiBackendFlags_RendererHasVtxOffset).
	//
	// An ImTextureID is an opaque key into a map that holds a strong reference to the texture and its
	// binding set; it is never dereferenced. User textures (viewport images, thumbnails) are
	// registered every frame they are drawn with RegisterTexture() and evicted after a few unused
	// frames. ImGui renders in display-encoded space into UNORM targets; sRGB targets use a shader
	// permutation that compensates for the hardware encode. Main thread only.
	class ImGuiRenderer
	{
	public:
		explicit ImGuiRenderer(GraphicsDevice& device);
		~ImGuiRenderer();

		ImGuiRenderer(const ImGuiRenderer&) = delete;
		ImGuiRenderer& operator=(const ImGuiRenderer&) = delete;

		// Installs the backend into the current ImGui context and creates the GPU resources. False
		// (logged) when they cannot be created.
		bool Init();
		// Removes the backend from the current context and releases every GPU resource (call after
		// GraphicsDevice::WaitIdle(), before ImGui::DestroyContext()).
		void Shutdown();
		bool IsInitialized() const { return m_Initialized; }

		// Handles ImGui's texture requests (create, update, destroy). Must run every frame, also when
		// nothing is drawn (minimized), so ImGui's view of its textures never drifts from the GPU.
		void UpdateTextures(ImDrawData* drawData, nvrhi::ICommandList* commandList);
		// Records the draw lists into `framebuffer` (one color attachment).
		void RenderDrawData(ImDrawData* drawData, nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer);
		// Ends the renderer's frame (after the command list was executed): evicts user textures that
		// were not used for a few frames.
		void EndFrame();

		// An ImTextureID for an NVRHI texture (sampled, ShaderResource resting state, display-encoded
		// UNORM content) that stays valid while the texture is used every frame. Usable directly with
		// ImGui::Image().
		ImTextureID RegisterTexture(nvrhi::ITexture* texture);

		const ImGuiRendererStats& GetStats() const { return m_Stats; }
		size_t GetTextureCount() const { return m_Textures.size(); }
	private:
		struct TextureEntry
		{
			nvrhi::TextureHandle Texture;
			nvrhi::BindingSetHandle BindingSet;
			uint64_t LastUsedFrame = 0;
			bool OwnedByImGui = false;
		};

		bool CreateDeviceObjects();
		void RecordTextureUpdates(ImDrawData* drawData, nvrhi::ICommandList* commandList);
		void RecordDrawData(ImDrawData* drawData, nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer);
		void CreateTexture(ImTextureData* texture, nvrhi::ICommandList* commandList);
		void UpdateTexture(ImTextureData* texture, nvrhi::ICommandList* commandList);
		void DestroyTexture(ImTextureData* texture);
		nvrhi::BindingSetHandle CreateTextureBindingSet(nvrhi::ITexture* texture);
		nvrhi::IGraphicsPipeline* GetPipeline(const nvrhi::FramebufferInfo& framebufferInfo);
		bool EnsureBufferCapacity(size_t vertexCount, size_t indexCount);
	private:
		GraphicsDevice& m_Device;
		bool m_Initialized = false;
		uint64_t m_FrameCounter = 0;

		nvrhi::ShaderHandle m_VertexShader;
		nvrhi::ShaderHandle m_PixelShader;
		nvrhi::ShaderHandle m_PixelShaderSrgb;
		nvrhi::InputLayoutHandle m_InputLayout;
		nvrhi::BindingLayoutHandle m_TextureLayout;
		nvrhi::BindingLayoutHandle m_SamplerLayout;
		nvrhi::SamplerHandle m_LinearSampler;
		nvrhi::SamplerHandle m_NearestSampler;
		nvrhi::BindingSetHandle m_LinearSamplerSet;
		nvrhi::BindingSetHandle m_NearestSamplerSet;
		std::unordered_map<nvrhi::FramebufferInfo, nvrhi::GraphicsPipelineHandle> m_Pipelines;

		nvrhi::BufferHandle m_VertexBuffer;
		nvrhi::BufferHandle m_IndexBuffer;
		size_t m_VertexCapacity = 0;
		size_t m_IndexCapacity = 0;
		std::vector<ImDrawVert> m_Vertices;
		std::vector<ImDrawIdx> m_Indices;

		std::unordered_map<ImTextureID, TextureEntry> m_Textures;
		ImGuiRendererStats m_Stats;
		bool m_UnknownTextureLogged = false;
	};

}
