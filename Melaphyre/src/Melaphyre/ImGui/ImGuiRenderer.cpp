#include "mppch.h"
#include "ImGuiRenderer.h"

#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"

#include <nvrhi/utils.h>

namespace Melaphyre {

	namespace {

		static_assert(sizeof(ImGuiProjection) == 16, "ImGuiProjection mirrors ImGuiPushConstants in ImGui.hlsl");
		static_assert(sizeof(ImDrawIdx) == 2 || sizeof(ImDrawIdx) == 4, "ImDrawIdx must be 16 or 32 bits");
		static_assert(sizeof(ImDrawVert) % 4 == 0, "vertex uploads must be whole 32-bit words");

		// Buffers grow by half again what is needed, and never below this.
		constexpr size_t MinimumBufferBytes = 64 * 1024;

		ImTextureID ToTextureID(nvrhi::ITexture* texture)
		{
			return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(texture));
		}

		ImGuiRenderState* GetRenderState()
		{
			return static_cast<ImGuiRenderState*>(ImGui::GetPlatformIO().Renderer_RenderState);
		}

		// The standard draw callbacks (ImGuiPlatformIO::DrawCallback_*) change the render state; the
		// next draw applies it.
		void ResetRenderStateCallback(const ImDrawList*, const ImDrawCmd*)
		{
			if (ImGuiRenderState* state = GetRenderState())
			{
				state->NearestSampling = false;
				state->ResetCount++;
			}
		}

		void SetSamplerLinearCallback(const ImDrawList*, const ImDrawCmd*)
		{
			if (ImGuiRenderState* state = GetRenderState())
				state->NearestSampling = false;
		}

		void SetSamplerNearestCallback(const ImDrawList*, const ImDrawCmd*)
		{
			if (ImGuiRenderState* state = GetRenderState())
				state->NearestSampling = true;
		}

		bool IsStandardDrawCallback(ImDrawCallback callback)
		{
			return callback == &ResetRenderStateCallback || callback == &SetSamplerLinearCallback || callback == &SetSamplerNearestCallback;
		}

		// NVRHI rounds small buffer writes up to whole 32-bit words, so uploads are padded to them.
		size_t AlignTo4(size_t bytes)
		{
			return (bytes + 3) & ~size_t(3);
		}

	}

	ImGuiProjection ComputeImGuiProjection(ImVec2 displayPos, ImVec2 displaySize)
	{
		ImGuiProjection projection;
		projection.Scale[0] = 2.0f / displaySize.x;
		projection.Scale[1] = -2.0f / displaySize.y;
		projection.Translate[0] = -1.0f - displayPos.x * projection.Scale[0];
		projection.Translate[1] = 1.0f - displayPos.y * projection.Scale[1];
		return projection;
	}

	std::optional<ImGuiScissor> ComputeImGuiScissor(const ImVec4& clipRect, ImVec2 clipOffset, ImVec2 clipScale, uint32_t framebufferWidth, uint32_t framebufferHeight)
	{
		const float width = static_cast<float>(framebufferWidth);
		const float height = static_cast<float>(framebufferHeight);
		const float minX = std::clamp((clipRect.x - clipOffset.x) * clipScale.x, 0.0f, width);
		const float minY = std::clamp((clipRect.y - clipOffset.y) * clipScale.y, 0.0f, height);
		const float maxX = std::clamp((clipRect.z - clipOffset.x) * clipScale.x, 0.0f, width);
		const float maxY = std::clamp((clipRect.w - clipOffset.y) * clipScale.y, 0.0f, height);
		// Also rejects NaN rectangles (every comparison with NaN is false).
		if (!(maxX > minX) || !(maxY > minY))
			return std::nullopt;

		ImGuiScissor scissor;
		scissor.MinX = static_cast<int32_t>(minX);
		scissor.MinY = static_cast<int32_t>(minY);
		scissor.MaxX = static_cast<int32_t>(maxX);
		scissor.MaxY = static_cast<int32_t>(maxY);
		if (scissor.MaxX <= scissor.MinX || scissor.MaxY <= scissor.MinY)
			return std::nullopt;
		return scissor;
	}

	ImGuiRenderer::ImGuiRenderer(GraphicsDevice& device)
		: m_Device(device)
	{
	}

	ImGuiRenderer::~ImGuiRenderer()
	{
		MP_CORE_ASSERT(!m_Initialized, "ImGuiRenderer destroyed without Shutdown()");
	}

	bool ImGuiRenderer::Init()
	{
		MP_PROFILE_FUNCTION();

		ImGuiIO& io = ImGui::GetIO();
		MP_CORE_ASSERT(io.BackendRendererUserData == nullptr, "An ImGui renderer backend is already installed");
		if (!CreateDeviceObjects())
		{
			MP_CORE_ERROR("Cannot create the GPU resources of the ImGui renderer");
			return false;
		}

		io.BackendRendererUserData = this;
		io.BackendRendererName = "melaphyre_nvrhi";
		io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;

		ImGuiPlatformIO& platformIO = ImGui::GetPlatformIO();
		const int maxTextureSize = static_cast<int>(std::min<uint32_t>(m_Device.GetInfo().MaxTextureDimension2D, static_cast<uint32_t>(std::numeric_limits<int>::max())));
		platformIO.Renderer_TextureMaxWidth = maxTextureSize;
		platformIO.Renderer_TextureMaxHeight = maxTextureSize;
		platformIO.DrawCallback_ResetRenderState = &ResetRenderStateCallback;
		platformIO.DrawCallback_SetSamplerLinear = &SetSamplerLinearCallback;
		platformIO.DrawCallback_SetSamplerNearest = &SetSamplerNearestCallback;

		m_Initialized = true;
		return true;
	}

	void ImGuiRenderer::Shutdown()
	{
		if (!m_Initialized)
			return;

		// Textures shared with other contexts (RefCount > 1) stay; ImGui recreates destroyed ones on
		// demand.
		for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
		{
			if (texture->RefCount == 1 && texture->Status != ImTextureStatus_Destroyed)
				DestroyTexture(texture);
		}
		m_Textures.clear();
		m_Pipelines.clear();
		m_VertexBuffer = nullptr;
		m_IndexBuffer = nullptr;
		m_VertexCapacity = 0;
		m_IndexCapacity = 0;
		m_LinearSamplerSet = nullptr;
		m_NearestSamplerSet = nullptr;
		m_LinearSampler = nullptr;
		m_NearestSampler = nullptr;
		m_TextureLayout = nullptr;
		m_SamplerLayout = nullptr;
		m_InputLayout = nullptr;
		m_VertexShader = nullptr;
		m_PixelShader = nullptr;
		m_PixelShaderSrgb = nullptr;

		ImGuiIO& io = ImGui::GetIO();
		io.BackendRendererUserData = nullptr;
		io.BackendRendererName = nullptr;
		io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures);
		ImGui::GetPlatformIO().ClearRendererHandlers();
		m_Initialized = false;
	}

	void ImGuiRenderer::UpdateTextures(ImDrawData* drawData, nvrhi::ICommandList* commandList)
	{
		MP_PROFILE_FUNCTION();

		RunGpuWork(m_Device, "ImGuiRenderer::UpdateTextures", [&]() {
			RecordTextureUpdates(drawData, commandList);
		});
	}

	void ImGuiRenderer::RenderDrawData(ImDrawData* drawData, nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer)
	{
		MP_PROFILE_FUNCTION();

		RunGpuWork(m_Device, "ImGuiRenderer::RenderDrawData", [&]() {
			RecordDrawData(drawData, commandList, framebuffer);
		});
		// Also after a failure: the render state lived on the stack of RecordDrawData().
		ImGui::GetPlatformIO().Renderer_RenderState = nullptr;
	}

	void ImGuiRenderer::RecordTextureUpdates(ImDrawData* drawData, nvrhi::ICommandList* commandList)
	{
		if (!drawData || !drawData->Textures)
			return;

		for (ImTextureData* texture : *drawData->Textures)
		{
			switch (texture->Status)
			{
				case ImTextureStatus_WantCreate: CreateTexture(texture, commandList); break;
				case ImTextureStatus_WantUpdates: UpdateTexture(texture, commandList); break;
				case ImTextureStatus_WantDestroy:
					// NVRHI keeps the texture alive while command lists that use it are in flight.
					if (texture->UnusedFrames > 0)
						DestroyTexture(texture);
					break;
				default: break;
			}
		}
	}

	void ImGuiRenderer::RecordDrawData(ImDrawData* drawData, nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer)
	{
		m_Stats.DrawCalls = 0;
		if (!drawData || !framebuffer || drawData->DisplaySize.x <= 0.0f || drawData->DisplaySize.y <= 0.0f || drawData->TotalVtxCount <= 0)
			return;

		const nvrhi::FramebufferInfoEx& framebufferInfo = framebuffer->getFramebufferInfo();
		nvrhi::IGraphicsPipeline* pipeline = GetPipeline(framebufferInfo);
		if (!pipeline)
			return;

		// All draw lists go into one vertex and one index buffer, uploaded with one write each.
		const size_t vertexCount = static_cast<size_t>(drawData->TotalVtxCount);
		const size_t indexCount = static_cast<size_t>(drawData->TotalIdxCount);
		if (!EnsureBufferCapacity(vertexCount, indexCount))
			return;
		m_Vertices.clear();
		m_Indices.clear();
		for (const ImDrawList* list : drawData->CmdLists)
		{
			m_Vertices.insert(m_Vertices.end(), list->VtxBuffer.Data, list->VtxBuffer.Data + list->VtxBuffer.Size);
			m_Indices.insert(m_Indices.end(), list->IdxBuffer.Data, list->IdxBuffer.Data + list->IdxBuffer.Size);
		}
		while ((m_Indices.size() * sizeof(ImDrawIdx)) % 4 != 0)
			m_Indices.push_back(0);
		commandList->writeBuffer(m_VertexBuffer, m_Vertices.data(), m_Vertices.size() * sizeof(ImDrawVert));
		commandList->writeBuffer(m_IndexBuffer, m_Indices.data(), m_Indices.size() * sizeof(ImDrawIdx));

		const ImGuiProjection projection = ComputeImGuiProjection(drawData->DisplayPos, drawData->DisplaySize);
		const uint32_t framebufferWidth = framebufferInfo.width;
		const uint32_t framebufferHeight = framebufferInfo.height;

		nvrhi::GraphicsState state;
		state.setPipeline(pipeline)
			.setFramebuffer(framebuffer)
			.addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(m_VertexBuffer).setSlot(0).setOffset(0))
			.setIndexBuffer(nvrhi::IndexBufferBinding().setBuffer(m_IndexBuffer).setFormat(sizeof(ImDrawIdx) == 2 ? nvrhi::Format::R16_UINT : nvrhi::Format::R32_UINT).setOffset(0));

		ImGuiRenderState renderState;
		renderState.CommandList = commandList;
		renderState.Framebuffer = framebuffer;
		ImGuiPlatformIO& platformIO = ImGui::GetPlatformIO();
		platformIO.Renderer_RenderState = &renderState;

		uint32_t globalVertexOffset = 0;
		uint32_t globalIndexOffset = 0;
		for (const ImDrawList* list : drawData->CmdLists)
		{
			for (const ImDrawCmd& command : list->CmdBuffer)
			{
				if (command.UserCallback != nullptr)
				{
					command.UserCallback(list, &command);
					// User callbacks may record native commands: drop NVRHI's cached state (nvrhi.h).
					if (!IsStandardDrawCallback(command.UserCallback))
						commandList->clearState();
					continue;
				}

				const std::optional<ImGuiScissor> scissor = ComputeImGuiScissor(command.ClipRect, drawData->DisplayPos, drawData->FramebufferScale, framebufferWidth, framebufferHeight);
				if (!scissor || command.ElemCount == 0)
					continue;

				// A texture whose creation failed is still waiting (GetTexID() would assert).
				if (command.TexRef._TexData && command.TexRef._TexData->Status != ImTextureStatus_OK)
					continue;
				const auto entry = m_Textures.find(command.GetTexID());
				if (entry == m_Textures.end())
				{
					m_Stats.UnknownTextureDraws++;
					if (!m_UnknownTextureLogged)
						MP_CORE_ERROR("ImGui draws an unregistered texture (ID 0x{:X}); use ImGuiRenderer::RegisterTexture()", command.GetTexID());
					m_UnknownTextureLogged = true;
					continue;
				}
				entry->second.LastUsedFrame = m_FrameCounter;

				state.bindings.resize(0);
				state.addBindingSet(entry->second.BindingSet).addBindingSet(renderState.NearestSampling ? m_NearestSamplerSet : m_LinearSamplerSet);
				state.viewport = nvrhi::ViewportState();
				state.viewport.addViewport(nvrhi::Viewport(static_cast<float>(framebufferWidth), static_cast<float>(framebufferHeight)));
				state.viewport.addScissorRect(nvrhi::Rect(scissor->MinX, scissor->MaxX, scissor->MinY, scissor->MaxY));
				commandList->setGraphicsState(state);
				commandList->setPushConstants(&projection, sizeof(projection));
				commandList->drawIndexed(nvrhi::DrawArguments()
						.setVertexCount(command.ElemCount)
						.setStartIndexLocation(command.IdxOffset + globalIndexOffset)
						.setStartVertexLocation(command.VtxOffset + globalVertexOffset));
				m_Stats.DrawCalls++;
			}
			globalIndexOffset += static_cast<uint32_t>(list->IdxBuffer.Size);
			globalVertexOffset += static_cast<uint32_t>(list->VtxBuffer.Size);
		}

		platformIO.Renderer_RenderState = nullptr;
	}

	void ImGuiRenderer::EndFrame()
	{
		// A user texture stays registered while ImGui::Image() uses it; afterwards its entry (one
		// reference, one binding set) goes once no frame in flight can still draw it.
		const uint64_t keepFrames = static_cast<uint64_t>(m_Device.GetFramesInFlight()) + 1;
		for (auto it = m_Textures.begin(); it != m_Textures.end();)
		{
			if (!it->second.OwnedByImGui && it->second.LastUsedFrame + keepFrames < m_FrameCounter)
				it = m_Textures.erase(it);
			else
				++it;
		}
		m_FrameCounter++;
	}

	ImTextureID ImGuiRenderer::RegisterTexture(nvrhi::ITexture* texture)
	{
		if (!texture)
			return ImTextureID_Invalid;

		const ImTextureID id = ToTextureID(texture);
		auto [entry, inserted] = m_Textures.try_emplace(id);
		if (inserted)
		{
			entry->second.Texture = texture;
			entry->second.BindingSet = CreateTextureBindingSet(texture);
			if (!entry->second.BindingSet)
			{
				m_Textures.erase(entry);
				return ImTextureID_Invalid;
			}
		}
		entry->second.LastUsedFrame = m_FrameCounter;
		return id;
	}

	bool ImGuiRenderer::CreateDeviceObjects()
	{
		ShaderLibrary& shaders = m_Device.GetShaderLibrary();
		m_VertexShader = shaders.GetShader("ImGui", nvrhi::ShaderType::Vertex);
		m_PixelShader = shaders.GetShader("ImGui", nvrhi::ShaderType::Pixel);
		const ShaderDefine srgbTarget[] = { { "MP_IMGUI_SRGB_TARGET", "1" } };
		m_PixelShaderSrgb = shaders.GetShader("ImGui", nvrhi::ShaderType::Pixel, srgbTarget);
		if (!m_VertexShader || !m_PixelShader || !m_PixelShaderSrgb)
			return false;

		const bool completed = RunGpuWork(m_Device, "ImGuiRenderer::Init", [&]() {
			nvrhi::IDevice* device = m_Device.GetDevice();

			// Locations follow the array order: POSITION 0, TEXCOORD 1, COLOR 2 (ImGui.hlsl).
			const nvrhi::VertexAttributeDesc attributes[] = {
				nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(static_cast<uint32_t>(offsetof(ImDrawVert, pos))).setElementStride(static_cast<uint32_t>(sizeof(ImDrawVert))),
				nvrhi::VertexAttributeDesc().setName("TEXCOORD").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(static_cast<uint32_t>(offsetof(ImDrawVert, uv))).setElementStride(static_cast<uint32_t>(sizeof(ImDrawVert))),
				nvrhi::VertexAttributeDesc().setName("COLOR").setFormat(nvrhi::Format::RGBA8_UNORM).setOffset(static_cast<uint32_t>(offsetof(ImDrawVert, col))).setElementStride(static_cast<uint32_t>(sizeof(ImDrawVert))),
			};
			m_InputLayout = device->createInputLayout(attributes, static_cast<uint32_t>(std::size(attributes)));

			nvrhi::BindingLayoutDesc textureLayout;
			textureLayout.setVisibility(nvrhi::ShaderType::Pixel).setRegisterSpaceAndDescriptorSet(0).addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
			m_TextureLayout = device->createBindingLayout(textureLayout);

			nvrhi::BindingLayoutDesc samplerLayout;
			samplerLayout.setVisibility(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel)
				.setRegisterSpaceAndDescriptorSet(1)
				.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(ImGuiProjection)))
				.addItem(nvrhi::BindingLayoutItem::Sampler(0));
			m_SamplerLayout = device->createBindingLayout(samplerLayout);

			// Wrap addressing like the official backends.
			m_LinearSampler = device->createSampler(nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Wrap));
			m_NearestSampler = device->createSampler(nvrhi::SamplerDesc().setAllFilters(false).setAllAddressModes(nvrhi::SamplerAddressMode::Wrap));
			if (!m_SamplerLayout || !m_LinearSampler || !m_NearestSampler)
				return;

			const auto createSamplerSet = [&](nvrhi::ISampler* sampler) {
				nvrhi::BindingSetDesc desc;
				desc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(ImGuiProjection))).addItem(nvrhi::BindingSetItem::Sampler(0, sampler));
				return device->createBindingSet(desc, m_SamplerLayout);
			};
			m_LinearSamplerSet = createSamplerSet(m_LinearSampler);
			m_NearestSamplerSet = createSamplerSet(m_NearestSampler);
		});
		return completed && m_InputLayout && m_TextureLayout && m_SamplerLayout && m_LinearSamplerSet && m_NearestSamplerSet;
	}

	void ImGuiRenderer::CreateTexture(ImTextureData* texture, nvrhi::ICommandList* commandList)
	{
		MP_CORE_ASSERT(texture->TexID == ImTextureID_Invalid && texture->BackendUserData == nullptr, "ImGui texture #{} is created twice", texture->UniqueID);
		if (texture->Format != ImTextureFormat_RGBA32)
		{
			MP_CORE_ERROR("ImGui texture #{} uses an unsupported pixel format (only RGBA32)", texture->UniqueID);
			return;
		}

		const std::string name = fmt::format("ImGui Texture #{}", texture->UniqueID);
		nvrhi::TextureHandle handle = m_Device.CreateTexture(GraphicsResources::Texture2D(name, static_cast<uint32_t>(texture->Width), static_cast<uint32_t>(texture->Height), nvrhi::Format::RGBA8_UNORM));
		nvrhi::BindingSetHandle bindingSet = handle ? CreateTextureBindingSet(handle) : nullptr;
		if (!handle || !bindingSet)
			return; // stays WantCreate; draws that use it are skipped

		commandList->writeTexture(handle, 0, 0, texture->GetPixels(), static_cast<size_t>(texture->GetPitch()));

		const ImTextureID id = ToTextureID(handle);
		TextureEntry& entry = m_Textures[id];
		entry.Texture = handle;
		entry.BindingSet = bindingSet;
		entry.LastUsedFrame = m_FrameCounter;
		entry.OwnedByImGui = true;

		// The ID and the status change together: ImGui asserts on an ID for a texture still being created.
		texture->SetTexID(id);
		texture->SetStatus(ImTextureStatus_OK);
		m_Stats.TexturesCreated++;
	}

	void ImGuiRenderer::UpdateTexture(ImTextureData* texture, nvrhi::ICommandList* commandList)
	{
		const auto entry = m_Textures.find(texture->TexID);
		if (entry == m_Textures.end())
		{
			MP_CORE_ERROR("ImGui updates texture #{}, which the renderer does not know", texture->UniqueID);
			return;
		}

		// ImGui only writes regions it never used before, so frames in flight are unaffected; one
		// staging copy covers the bounding box of all updates.
		const ImTextureRect& rect = texture->UpdateRect;
		if (rect.w == 0 || rect.h == 0)
		{
			texture->SetStatus(ImTextureStatus_OK);
			return;
		}

		nvrhi::IDevice* device = m_Device.GetDevice();
		nvrhi::TextureDesc stagingDesc;
		stagingDesc.setWidth(rect.w).setHeight(rect.h).setFormat(nvrhi::Format::RGBA8_UNORM).setDebugName(fmt::format("ImGui Texture #{} Update", texture->UniqueID));
		nvrhi::StagingTextureHandle staging = device->createStagingTexture(stagingDesc, nvrhi::CpuAccessMode::Write);
		if (!staging)
		{
			MP_CORE_ERROR("Cannot create the staging texture for an update of ImGui texture #{}", texture->UniqueID);
			return;
		}

		size_t rowPitch = 0;
		auto* mapped = static_cast<uint8_t*>(device->mapStagingTexture(staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Write, &rowPitch));
		if (!mapped)
		{
			MP_CORE_ERROR("Cannot map the staging texture for an update of ImGui texture #{}", texture->UniqueID);
			return;
		}
		const size_t rowBytes = static_cast<size_t>(rect.w) * 4;
		for (int row = 0; row < rect.h; row++)
			std::memcpy(mapped + static_cast<size_t>(row) * rowPitch, texture->GetPixelsAt(rect.x, rect.y + row), rowBytes);
		device->unmapStagingTexture(staging);

		commandList->copyTexture(entry->second.Texture, nvrhi::TextureSlice().setOrigin(rect.x, rect.y).setWidth(rect.w).setHeight(rect.h), staging, nvrhi::TextureSlice());
		texture->SetStatus(ImTextureStatus_OK);
		m_Stats.TexturesUpdated++;
	}

	void ImGuiRenderer::DestroyTexture(ImTextureData* texture)
	{
		m_Textures.erase(texture->TexID);
		texture->SetTexID(ImTextureID_Invalid);
		texture->BackendUserData = nullptr;
		texture->SetStatus(ImTextureStatus_Destroyed);
		m_Stats.TexturesDestroyed++;
	}

	nvrhi::BindingSetHandle ImGuiRenderer::CreateTextureBindingSet(nvrhi::ITexture* texture)
	{
		nvrhi::BindingSetHandle bindingSet;
		RunGpuWork(m_Device, "ImGuiRenderer::CreateTextureBindingSet", [&]() {
			bindingSet = m_Device.GetDevice()->createBindingSet(nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::Texture_SRV(0, texture)), m_TextureLayout);
		});
		if (!bindingSet)
			MP_CORE_ERROR("Cannot create the ImGui binding set for texture '{}'", texture->getDesc().debugName);
		return bindingSet;
	}

	nvrhi::IGraphicsPipeline* ImGuiRenderer::GetPipeline(const nvrhi::FramebufferInfo& framebufferInfo)
	{
		if (const auto cached = m_Pipelines.find(framebufferInfo); cached != m_Pipelines.end())
			return cached->second;

		const bool srgbTarget = !framebufferInfo.colorFormats.empty() && nvrhi::getFormatInfo(framebufferInfo.colorFormats[0]).isSRGB;

		nvrhi::GraphicsPipelineDesc desc;
		desc.setPrimType(nvrhi::PrimitiveType::TriangleList)
			.setInputLayout(m_InputLayout)
			.setVertexShader(m_VertexShader)
			.setPixelShader(srgbTarget ? m_PixelShaderSrgb : m_PixelShader)
			.addBindingLayout(m_TextureLayout)
			.addBindingLayout(m_SamplerLayout);
		desc.renderState.blendState.targets[0]
			.setBlendEnable(true)
			.setSrcBlend(nvrhi::BlendFactor::SrcAlpha)
			.setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
			.setBlendOp(nvrhi::BlendOp::Add)
			.setSrcBlendAlpha(nvrhi::BlendFactor::One)
			.setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha)
			.setBlendOpAlpha(nvrhi::BlendOp::Add);
		desc.renderState.rasterState.setCullNone();
		desc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);

		nvrhi::GraphicsPipelineHandle pipeline;
		RunGpuWork(m_Device, "ImGuiRenderer::GetPipeline", [&]() {
			pipeline = m_Device.GetDevice()->createGraphicsPipeline(desc, framebufferInfo);
		});
		if (!pipeline)
		{
			MP_CORE_ERROR("Cannot create the ImGui pipeline for {} targets", framebufferInfo.colorFormats.empty() ? "color-less" : nvrhi::getFormatInfo(framebufferInfo.colorFormats[0]).name);
			return nullptr;
		}
		m_Pipelines.emplace(framebufferInfo, pipeline);
		return pipeline;
	}

	bool ImGuiRenderer::EnsureBufferCapacity(size_t vertexCount, size_t indexCount)
	{
		// One extra index keeps the padded index upload (whole 32-bit words) inside the buffer.
		indexCount += 1;
		if (vertexCount > m_VertexCapacity || !m_VertexBuffer)
		{
			const size_t capacity = std::max(vertexCount + vertexCount / 2, MinimumBufferBytes / sizeof(ImDrawVert));
			m_VertexBuffer = m_Device.CreateBuffer(GraphicsResources::VertexBuffer("ImGui Vertex Buffer", AlignTo4(capacity * sizeof(ImDrawVert))));
			m_VertexCapacity = m_VertexBuffer ? capacity : 0;
		}
		if (indexCount > m_IndexCapacity || !m_IndexBuffer)
		{
			const size_t capacity = std::max(indexCount + indexCount / 2, MinimumBufferBytes / sizeof(ImDrawIdx));
			m_IndexBuffer = m_Device.CreateBuffer(GraphicsResources::IndexBuffer("ImGui Index Buffer", AlignTo4(capacity * sizeof(ImDrawIdx))));
			m_IndexCapacity = m_IndexBuffer ? capacity : 0;
		}
		return m_VertexBuffer && m_IndexBuffer;
	}

}
