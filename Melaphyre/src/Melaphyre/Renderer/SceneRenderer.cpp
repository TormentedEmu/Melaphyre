#include "mppch.h"
#include "SceneRenderer.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRendererInternal.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"
#include "Melaphyre/Renderer/SkinnedMeshCache.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include "ShaderInterop/DrawConstants.h"
#include "ShaderInterop/FrameConstants.h"
#include "ShaderInterop/PassConstants.h"

#include <stb_image_write.h>

namespace Melaphyre {

	namespace {

		void AppendPngBytes(void* context, void* data, int size)
		{
			auto* bytes = static_cast<std::vector<uint8_t>*>(context);
			const auto* begin = static_cast<const uint8_t*>(data);
			bytes->insert(bytes->end(), begin, begin + size);
		}

		nvrhi::ShaderHandle LoadShader(ShaderLibrary& shaders, std::string_view name, nvrhi::ShaderType stage, std::span<const ShaderDefine> defines, bool& complete)
		{
			nvrhi::ShaderHandle shader = shaders.GetShader(name, stage, defines);
			complete = complete && shader != nullptr;
			return shader;
		}

		// Depth attachments are never read-only: NVRHI stores every attachment at the end of a render
		// pass, which synchronization validation counts as a write the read-only layout does not cover.
		// Passes that only test depth use pipelines without depth writes instead.
		nvrhi::FramebufferHandle CreateFramebuffer(nvrhi::IDevice* device, nvrhi::ITexture* color, nvrhi::ITexture* depth, uint32_t mipLevel = 0)
		{
			nvrhi::FramebufferDesc desc;
			if (color)
				desc.addColorAttachment(nvrhi::FramebufferAttachment().setTexture(color).setMipLevel(mipLevel));
			if (depth)
				desc.setDepthAttachment(depth);
			return device->createFramebuffer(desc);
		}

		nvrhi::BufferDesc ConstantBufferDesc(const std::string& name, uint32_t size)
		{
			nvrhi::BufferDesc desc;
			desc.setByteSize(size).setIsConstantBuffer(true).setDebugName(name).setInitialState(nvrhi::ResourceStates::ConstantBuffer).setKeepInitialState(true);
			return desc;
		}

	}

	uint32_t PackColorRGBA8(const glm::vec4& color)
	{
		const glm::vec4 clamped = glm::clamp(color, glm::vec4(0.0f), glm::vec4(1.0f));
		const auto channel = [&](int index) { return static_cast<uint32_t>(clamped[index] * 255.0f + 0.5f); };
		return channel(0) | (channel(1) << 8) | (channel(2) << 16) | (channel(3) << 24);
	}

	nvrhi::Viewport GetFramebufferViewport(nvrhi::IFramebuffer* framebuffer)
	{
		const nvrhi::FramebufferInfoEx& info = framebuffer->getFramebufferInfo();
		return nvrhi::Viewport(static_cast<float>(info.width), static_cast<float>(info.height));
	}

	void DrawFullscreenPass(nvrhi::ICommandList* commandList, nvrhi::IGraphicsPipeline* pipeline, nvrhi::IFramebuffer* framebuffer, nvrhi::IBindingSet* bindings, const void* pushConstants, uint32_t pushConstantsSize)
	{
		if (!pipeline || !framebuffer)
			return;
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(framebuffer);
		if (bindings)
			state.addBindingSet(bindings);
		state.viewport.addViewportAndScissorRect(GetFramebufferViewport(framebuffer));
		commandList->setGraphicsState(state);
		if (pushConstants)
			commandList->setPushConstants(pushConstants, pushConstantsSize);
		commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
	}

	SceneRenderer::SceneRenderer(const SceneRendererSpecification& specification)
		: m_Specification(specification), m_Pipelines(CreateScope<Pipelines>())
	{
		MP_PROFILE_FUNCTION();

		m_ProfilePass = CreateScope<RenderPassId>(m_Specification.DebugName.c_str(), ProfileCategory::Rendering);

		if (!Renderer::IsInitialized())
		{
			MP_CORE_ERROR("SceneRenderer '{}': the renderer is not initialized (no graphics device); nothing is rendered", m_Specification.DebugName);
			return;
		}
		m_Context = &Renderer::GetContext();
		m_Ready = CreateDeviceObjects();
		if (!m_Ready)
			MP_CORE_ERROR("SceneRenderer '{}': its GPU resources could not be created; nothing is rendered", m_Specification.DebugName);
		else
		{
			// Without it skinned meshes still draw, in their bind pose (it reports why).
			m_Skinning = CreateScope<SkinnedMeshCache>(*m_Context, m_Specification.DebugName);
			if (!m_Skinning->IsReady())
				m_Skinning.reset();
		}
	}

	SceneRenderer::~SceneRenderer()
	{
		// Pending callbacks never run: the results would arrive after their owner is gone.
		m_PendingPicks.clear();
		m_PickSlots.clear();
		// Pipelines built with this renderer's pass layouts would otherwise live as long as the context.
		if (m_Context)
		{
			const Pipelines& p = *m_Pipelines;
			for (nvrhi::IBindingLayout* layout : { p.AODepthLayout.Get(), p.GTAOLayout.Get(), p.AOFilterLayout.Get(), p.BloomLayout.Get(), p.CompositeLayout.Get(), p.FXAALayout.Get(), p.BlitLayout.Get(), p.OutlineLayout.Get(),
					 p.OverlayMeshLayout.Get(), p.GridLayout.Get(), p.LineLayout.Get(), p.TextLayout.Get(), p.IconLayout.Get() })
			{
				if (layout)
					m_Context->GetPipelines().EvictUsing(layout);
			}
		}
	}

	bool SceneRenderer::CreateDeviceObjects()
	{
		GraphicsDevice& device = m_Context->GetDevice();
		ShaderLibrary& shaders = m_Context->GetShaders();
		Pipelines& p = *m_Pipelines;
		bool complete = true;

		const ShaderDefine masked[] = { { "MP_ALPHA_MASK" } };
		const ShaderDefine pick[] = { { "MP_WRITE_PICK_ID" } };
		const ShaderDefine maskedPick[] = { { "MP_ALPHA_MASK" }, { "MP_WRITE_PICK_ID" } };
		p.FullscreenVS = LoadShader(shaders, "Fullscreen", nvrhi::ShaderType::Vertex, {}, complete);
		p.ShadowVS = LoadShader(shaders, "ShadowDepth", nvrhi::ShaderType::Vertex, {}, complete);
		p.ShadowMaskedVS = LoadShader(shaders, "ShadowDepth", nvrhi::ShaderType::Vertex, masked, complete);
		p.ShadowMaskedPS = LoadShader(shaders, "ShadowDepth", nvrhi::ShaderType::Pixel, masked, complete);
		p.PrepassVS[0] = LoadShader(shaders, "Prepass", nvrhi::ShaderType::Vertex, {}, complete);
		p.PrepassVS[1] = LoadShader(shaders, "Prepass", nvrhi::ShaderType::Vertex, masked, complete);
		p.PrepassPS[0] = LoadShader(shaders, "Prepass", nvrhi::ShaderType::Pixel, {}, complete);
		p.PrepassPS[1] = LoadShader(shaders, "Prepass", nvrhi::ShaderType::Pixel, masked, complete);
		p.PrepassPS[2] = LoadShader(shaders, "Prepass", nvrhi::ShaderType::Pixel, pick, complete);
		p.PrepassPS[3] = LoadShader(shaders, "Prepass", nvrhi::ShaderType::Pixel, maskedPick, complete);
		p.ForwardVS = LoadShader(shaders, "ForwardPBR", nvrhi::ShaderType::Vertex, {}, complete);
		for (uint32_t burley = 0; burley < 2; burley++)
		{
			for (uint32_t mode = 0; mode < 3; mode++)
			{
				const std::string modeValue = std::to_string(mode);
				std::vector<ShaderDefine> defines;
				if (mode != 0)
					defines.emplace_back("MP_ALPHA_MODE", modeValue);
				if (burley)
					defines.emplace_back("MP_DIFFUSE_BURLEY");
				p.ForwardPS[mode + 3 * burley] = LoadShader(shaders, "ForwardPBR", nvrhi::ShaderType::Pixel, defines, complete);
			}
		}
		for (uint32_t mode = 0; mode < 3; mode++)
		{
			const std::string modeValue = std::to_string(mode);
			std::vector<ShaderDefine> defines = { { "MP_SHADING_MODEL", "1" } };
			if (mode != 0)
				defines.emplace_back("MP_ALPHA_MODE", modeValue);
			p.ForwardPS[6 + mode] = LoadShader(shaders, "ForwardPBR", nvrhi::ShaderType::Pixel, defines, complete);
		}
		p.SkyboxVS = LoadShader(shaders, "Skybox", nvrhi::ShaderType::Vertex, {}, complete);
		p.SkyboxPS = LoadShader(shaders, "Skybox", nvrhi::ShaderType::Pixel, {}, complete);
		const ShaderDefine firstMip[] = { { "MP_FIRST_MIP" } };
		p.AODepthFirstPS = LoadShader(shaders, "GTAOPrefilterDepth", nvrhi::ShaderType::Pixel, firstMip, complete);
		p.AODepthPS = LoadShader(shaders, "GTAOPrefilterDepth", nvrhi::ShaderType::Pixel, {}, complete);
		p.GTAOPS = LoadShader(shaders, "GTAOMain", nvrhi::ShaderType::Pixel, {}, complete);
		p.DenoisePS = LoadShader(shaders, "GTAODenoise", nvrhi::ShaderType::Pixel, {}, complete);
		p.UpsamplePS = LoadShader(shaders, "GTAOUpsample", nvrhi::ShaderType::Pixel, {}, complete);
		const ShaderDefine firstPass[] = { { "MP_FIRST_PASS" } };
		p.BloomDownFirstPS = LoadShader(shaders, "BloomDownsample", nvrhi::ShaderType::Pixel, firstPass, complete);
		p.BloomDownPS = LoadShader(shaders, "BloomDownsample", nvrhi::ShaderType::Pixel, {}, complete);
		p.BloomUpPS = LoadShader(shaders, "BloomUpsample", nvrhi::ShaderType::Pixel, {}, complete);
		for (uint32_t tonemapper = 0; tonemapper < p.CompositePS.size(); tonemapper++)
		{
			const std::string value = std::to_string(tonemapper);
			const ShaderDefine defines[] = { { "MP_TONEMAPPER", value } };
			p.CompositePS[tonemapper] = LoadShader(shaders, "Composite", nvrhi::ShaderType::Pixel, defines, complete);
		}
		p.FXAAPS = LoadShader(shaders, "FXAA", nvrhi::ShaderType::Pixel, {}, complete);
		p.BlitPS = LoadShader(shaders, "Blit", nvrhi::ShaderType::Pixel, {}, complete);
		p.OverlayMeshVS = LoadShader(shaders, "OverlayMesh", nvrhi::ShaderType::Vertex, {}, complete);
		p.SelectionMaskPS = LoadShader(shaders, "SelectionMask", nvrhi::ShaderType::Pixel, {}, complete);
		p.WireframePS = LoadShader(shaders, "Wireframe", nvrhi::ShaderType::Pixel, {}, complete);
		p.OverlayPickVS = LoadShader(shaders, "OverlayPick", nvrhi::ShaderType::Vertex, {}, complete);
		p.OverlayPickPS = LoadShader(shaders, "OverlayPick", nvrhi::ShaderType::Pixel, {}, complete);
		p.OutlinePS = LoadShader(shaders, "Outline", nvrhi::ShaderType::Pixel, {}, complete);
		p.GridVS = LoadShader(shaders, "Grid", nvrhi::ShaderType::Vertex, {}, complete);
		p.GridPS = LoadShader(shaders, "Grid", nvrhi::ShaderType::Pixel, {}, complete);
		p.LinesVS = LoadShader(shaders, "Lines", nvrhi::ShaderType::Vertex, {}, complete);
		p.LinesPS = LoadShader(shaders, "Lines", nvrhi::ShaderType::Pixel, {}, complete);
		const ShaderDefine worldSpace[] = { { "MP_WORLD_SPACE" } };
		p.TextVS = LoadShader(shaders, "Text", nvrhi::ShaderType::Vertex, {}, complete);
		p.TextWorldVS = LoadShader(shaders, "Text", nvrhi::ShaderType::Vertex, worldSpace, complete);
		p.TextPS = LoadShader(shaders, "Text", nvrhi::ShaderType::Pixel, {}, complete);
		p.IconVS = LoadShader(shaders, "Icon", nvrhi::ShaderType::Vertex, {}, complete);
		p.IconPS = LoadShader(shaders, "Icon", nvrhi::ShaderType::Pixel, {}, complete);
		p.IconPickPS = LoadShader(shaders, "Icon", nvrhi::ShaderType::Pixel, pick, complete);
		nvrhi::ShaderHandle histogramCS = LoadShader(shaders, "LuminanceHistogram", nvrhi::ShaderType::Compute, {}, complete);
		nvrhi::ShaderHandle exposureCS = LoadShader(shaders, "ExposureAdapt", nvrhi::ShaderType::Compute, {}, complete);
		if (!complete)
			return false;

		const std::string& name = m_Specification.DebugName;
		const RendererSpecification& shared = m_Context->GetSpecification();
		m_FrameBuffer = device.CreateBuffer(ConstantBufferDesc(fmt::format("{} Frame Constants", name), sizeof(Interop::FrameConstants)));
		m_ViewBuffer = device.CreateBuffer(ConstantBufferDesc(fmt::format("{} View Constants", name), sizeof(Interop::ViewConstants)));
		m_LightBuffer = device.CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} Lights", name), sizeof(Interop::LightData), std::max(m_Specification.Settings.MaxLights, 1u)));
		m_ShadowBuffer = device.CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} Shadow Data", name), sizeof(Interop::ShadowData), std::max(MaxShadowData, RendererContext::MaxSpotShadows + shared.MaxPointShadows)));
		m_ExposureBuffer = device.CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} Exposure", name), sizeof(glm::vec4), 1, true));
		nvrhi::BufferDesc histogram;
		histogram.setByteSize(256 * sizeof(uint32_t)).setCanHaveUAVs(true).setCanHaveRawViews(true).setDebugName(fmt::format("{} Luminance Histogram", name)).enableAutomaticStateTracking(nvrhi::ResourceStates::UnorderedAccess);
		m_HistogramBuffer = device.CreateBuffer(histogram);
		if (!m_FrameBuffer || !m_ViewBuffer || !m_LightBuffer || !m_ShadowBuffer || !m_ExposureBuffer || !m_HistogramBuffer)
			return false;
		// The instance buffers exist from the start (binding sets reference them) and grow with the scenes.
		if (!EnsureBufferCapacity(m_InstanceBuffer, m_InstanceCapacity, InitialInstanceCapacity, sizeof(Interop::InstanceData), "Mesh Instances") ||
			!EnsureBufferCapacity(m_InstanceIndexBuffer, m_InstanceIndexCapacity, InitialInstanceCapacity, sizeof(uint32_t), "Mesh Instance Indices"))
			return false;

		bool created = false;
		RunGpuWork(device, "SceneRenderer::CreateDeviceObjects", [&]() {
			nvrhi::IDevice* nvrhiDevice = device.GetDevice();
			m_CommandList = nvrhiDevice->createCommandList();

			const auto layout = [&](uint32_t space, nvrhi::ShaderType visibility) {
				nvrhi::BindingLayoutDesc desc;
				desc.setVisibility(visibility).setRegisterSpaceAndDescriptorSet(space);
				return desc;
			};
			using Item = nvrhi::BindingLayoutItem;
			p.AODepthLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::PushConstants(0, sizeof(Interop::AODepthConstants))));
			p.GTAOLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::Texture_SRV(1)).addItem(Item::Sampler(0)).addItem(Item::PushConstants(0, sizeof(Interop::GTAOConstants))));
			p.AOFilterLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::Texture_SRV(1)).addItem(Item::Texture_SRV(2)).addItem(Item::PushConstants(0, sizeof(Interop::AOFilterConstants))));
			p.HistogramLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Compute).addItem(Item::Texture_SRV(0)).addItem(Item::RawBuffer_UAV(0)).addItem(Item::PushConstants(0, sizeof(Interop::HistogramConstants))));
			p.ExposureLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Compute).addItem(Item::RawBuffer_SRV(0)).addItem(Item::StructuredBuffer_UAV(0)).addItem(Item::PushConstants(0, sizeof(Interop::ExposureConstants))));
			p.BloomLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::StructuredBuffer_SRV(1)).addItem(Item::Sampler(0)).addItem(Item::PushConstants(0, sizeof(Interop::BloomConstants))));
			p.CompositeLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::Texture_SRV(1)).addItem(Item::StructuredBuffer_SRV(2)).addItem(Item::Sampler(0)).addItem(Item::PushConstants(0, sizeof(Interop::CompositeConstants))));
			p.FXAALayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::Sampler(0)).addItem(Item::PushConstants(0, sizeof(Interop::FXAAConstants))));
			p.BlitLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::Sampler(0)).addItem(Item::PushConstants(0, sizeof(Interop::BlitConstants))));
			p.OutlineLayout = nvrhiDevice->createBindingLayout(layout(0, nvrhi::ShaderType::Pixel).addItem(Item::Texture_SRV(0)).addItem(Item::PushConstants(0, sizeof(Interop::OutlineConstants))));
			p.OverlayMeshLayout = nvrhiDevice->createBindingLayout(layout(1, nvrhi::ShaderType::AllGraphics)
					.addItem(Item::ConstantBuffer(0))
					.addItem(Item::StructuredBuffer_SRV(InstanceBufferSlot))
					.addItem(Item::StructuredBuffer_SRV(InstanceIndexBufferSlot))
					.addItem(Item::PushConstants(PushConstantSlotWithCB, sizeof(Interop::OverlayDrawConstants))));
			p.GridLayout = nvrhiDevice->createBindingLayout(layout(1, nvrhi::ShaderType::AllGraphics).addItem(Item::ConstantBuffer(0)).addItem(Item::PushConstants(PushConstantSlotWithCB, sizeof(Interop::GridConstants))));
			p.LineLayout = nvrhiDevice->createBindingLayout(layout(1, nvrhi::ShaderType::AllGraphics).addItem(Item::ConstantBuffer(0)).addItem(Item::StructuredBuffer_SRV(0)).addItem(Item::PushConstants(PushConstantSlotWithCB, sizeof(Interop::LineDrawConstants))));
			p.TextLayout = nvrhiDevice->createBindingLayout(layout(1, nvrhi::ShaderType::AllGraphics).addItem(Item::ConstantBuffer(0)).addItem(Item::StructuredBuffer_SRV(0)).addItem(Item::Texture_SRV(1)).addItem(Item::Sampler(0)).addItem(Item::PushConstants(PushConstantSlotWithCB, sizeof(Interop::TextDrawConstants))));
			p.IconLayout = nvrhiDevice->createBindingLayout(layout(1, nvrhi::ShaderType::AllGraphics).addItem(Item::ConstantBuffer(0)).addItem(Item::PushConstants(PushConstantSlotWithCB, sizeof(Interop::IconDrawConstants))));

			if (p.HistogramLayout && p.ExposureLayout)
			{
				p.HistogramPipeline = nvrhiDevice->createComputePipeline(nvrhi::ComputePipelineDesc().setComputeShader(histogramCS).addBindingLayout(p.HistogramLayout));
				p.ExposurePipeline = nvrhiDevice->createComputePipeline(nvrhi::ComputePipelineDesc().setComputeShader(exposureCS).addBindingLayout(p.ExposureLayout));
				p.ExposureSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
																  .addItem(nvrhi::BindingSetItem::RawBuffer_SRV(0, m_HistogramBuffer))
																  .addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(0, m_ExposureBuffer))
																  .addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(Interop::ExposureConstants))),
					p.ExposureLayout);
			}

			// Sets that only reference size-independent resources.
			m_FrameSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
														   .addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_FrameBuffer))
														   .addItem(nvrhi::BindingSetItem::Texture_SRV(0, m_Context->GetBRDFLut()))
														   .addItem(nvrhi::BindingSetItem::Sampler(0, m_Context->GetLinearClampSampler()))
														   .addItem(nvrhi::BindingSetItem::Sampler(1, m_Context->GetLinearWrapSampler()))
														   .addItem(nvrhi::BindingSetItem::Sampler(2, m_Context->GetPointClampSampler()))
														   .addItem(nvrhi::BindingSetItem::Sampler(3, m_Context->GetShadowCompareSampler())),
				m_Context->GetFrameLayout());
			m_GridViewSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
															  .addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_ViewBuffer))
															  .addItem(nvrhi::BindingSetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::GridConstants))),
				p.GridLayout);
			m_IconViewSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
															  .addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_ViewBuffer))
															  .addItem(nvrhi::BindingSetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::IconDrawConstants))),
				p.IconLayout);

			for (uint32_t slot = 0; slot < PickSlotCount; slot++)
			{
				PickSlot& pickSlot = m_PickSlots.emplace_back();
				pickSlot.Staging = nvrhiDevice->createStagingTexture(nvrhi::TextureDesc().setWidth(1).setHeight(1).setFormat(EntityIDFormat).setDebugName(fmt::format("{} Pick Readback {}", name, slot)), nvrhi::CpuAccessMode::Read);
				pickSlot.Query = nvrhiDevice->createEventQuery();
			}
			const bool picksCreated = std::all_of(m_PickSlots.begin(), m_PickSlots.end(), [](const PickSlot& slot) { return slot.Staging && slot.Query; });

			created = m_CommandList && p.AODepthLayout && p.GTAOLayout && p.AOFilterLayout && p.HistogramLayout && p.ExposureLayout && p.BloomLayout && p.CompositeLayout && p.FXAALayout && p.BlitLayout && p.OutlineLayout &&
				p.OverlayMeshLayout && p.GridLayout && p.LineLayout && p.TextLayout && p.IconLayout && p.HistogramPipeline && p.ExposurePipeline && p.ExposureSet && m_FrameSet && m_GridViewSet && m_IconViewSet && picksCreated;
		});
		created = created && CreateInstanceBindingSets();
		// A 2D or particle renderer that fails is logged and draws nothing; the 3D scene still renders.
		if (created)
		{
			m_Renderer2D = CreateScope<Renderer2D>(*m_Context, m_ViewBuffer, name);
			m_Particles = CreateScope<ParticleRenderer>(*m_Context, m_ViewBuffer, name);
		}
		return created;
	}

	void SceneRenderer::SetViewportSize(uint32_t width, uint32_t height)
	{
		if (m_Specification.Width != width || m_Specification.Height != height)
		{
			m_Specification.Width = width;
			m_Specification.Height = height;
			m_NeedsResize = true;
		}
	}

	void SceneRenderer::SetSettings(const SceneRendererSettings& settings)
	{
		const bool aoChanged = settings.AmbientOcclusion != m_Specification.Settings.AmbientOcclusion;
		const uint32_t maxLights = m_Specification.Settings.MaxLights;
		m_Specification.Settings = settings;
		// The light buffer was sized at creation.
		m_Specification.Settings.MaxLights = std::min(std::max(settings.MaxLights, 1u), maxLights);
		if (aoChanged)
			m_NeedsResize = true;
	}

	bool SceneRenderer::EnsureTargets()
	{
		if (m_NeedsResize || (!m_Targets && !m_TargetsFailed))
		{
			CreateTargets();
			m_NeedsResize = false;
			// A failure (logged) is retried only after the next size change.
			m_TargetsFailed = !m_Targets;
		}
		return m_Targets != nullptr;
	}

	void SceneRenderer::ReleaseTargets()
	{
		m_Targets.reset();
		m_Output = nullptr;
		m_ViewSet = nullptr;
	}

	void SceneRenderer::CreateTargets()
	{
		MP_PROFILE_FUNCTION();

		const uint64_t generation = m_Targets ? m_Targets->Generation + 1 : 1;
		ReleaseTargets();
		const uint32_t width = m_Specification.Width;
		const uint32_t height = m_Specification.Height;
		if (width == 0 || height == 0)
			return;

		GraphicsDevice& device = m_Context->GetDevice();
		const uint32_t maxSize = device.GetInfo().MaxTextureDimension2D;
		if (width > maxSize || height > maxSize)
		{
			MP_CORE_ERROR("SceneRenderer '{}': {}x{} exceeds the GPU's texture size limit of {}", m_Specification.DebugName, width, height, maxSize);
			return;
		}

		Scope<Targets> targets = CreateScope<Targets>();
		Targets& t = *targets;
		t.Generation = generation;
		t.Width = width;
		t.Height = height;
		const std::string& name = m_Specification.DebugName;
		const auto target = [&](const char* label, uint32_t w, uint32_t h, nvrhi::Format format, uint32_t mips = 1) {
			nvrhi::TextureDesc desc = GraphicsResources::RenderTarget(fmt::format("{} {}", name, label), w, h, format);
			desc.setMipLevels(mips);
			return device.CreateTexture(desc);
		};

		t.Depth = device.CreateTexture(GraphicsResources::DepthTarget(fmt::format("{} Depth", name), width, height, DepthFormat, 0.0f));
		t.Normals = target("Normals", width, height, NormalFormat);
		t.HDR = target("HDR Color", width, height, HDRFormat);
		t.LDR = target("LDR Color", width, height, OutputFormat);
		t.Output = target("Output", width, height, OutputFormat);
		if (m_Specification.EditorView)
		{
			t.EntityID = target("Entity ID", width, height, EntityIDFormat);
			t.SelectionMask = target("Selection Mask", width, height, MaskFormat);
		}

		t.HalfResolutionAO = m_Specification.Settings.AmbientOcclusion != AmbientOcclusionQuality::High;
		t.AOWidth = t.HalfResolutionAO ? (width + 1) / 2 : width;
		t.AOHeight = t.HalfResolutionAO ? (height + 1) / 2 : height;
		t.AODepth = target("AO Depth", t.AOWidth, t.AOHeight, AODepthFormat, std::min(AODepthMips, GraphicsResources::GetMipLevelCount(t.AOWidth, t.AOHeight)));
		t.AOTerm = target("AO Term", t.AOWidth, t.AOHeight, AOFormat);
		t.AOPong = target("AO Pong", t.AOWidth, t.AOHeight, AOFormat);
		t.AmbientOcclusion = target("Ambient Occlusion", width, height, AOFormat);

		t.BloomWidth = std::max(1u, (width + 1) / 2);
		t.BloomHeight = std::max(1u, (height + 1) / 2);
		t.BloomMips = 1;
		while (t.BloomMips < MaxBloomMips && std::min(t.BloomWidth, t.BloomHeight) >> t.BloomMips >= 4)
			t.BloomMips++;
		t.Bloom = target("Bloom", t.BloomWidth, t.BloomHeight, HDRFormat, t.BloomMips);

		const bool texturesCreated = t.Depth && t.Normals && t.HDR && t.LDR && t.Output && t.AODepth && t.AOTerm && t.AOPong && t.AmbientOcclusion && t.Bloom && (!m_Specification.EditorView || (t.EntityID && t.SelectionMask));
		if (!texturesCreated)
			return;

		bool created = false;
		RunGpuWork(device, "SceneRenderer::CreateTargets", [&]() {
			nvrhi::IDevice* nvrhiDevice = device.GetDevice();
			const Pipelines& p = *m_Pipelines;
			using SetItem = nvrhi::BindingSetItem;

			nvrhi::FramebufferDesc prepass;
			prepass.addColorAttachment(t.Normals);
			if (t.EntityID)
				prepass.addColorAttachment(t.EntityID);
			prepass.setDepthAttachment(t.Depth);
			t.PrepassFramebuffer = nvrhiDevice->createFramebuffer(prepass);
			t.ForwardFramebuffer = CreateFramebuffer(nvrhiDevice, t.HDR, t.Depth);
			t.LDRFramebuffer = CreateFramebuffer(nvrhiDevice, t.LDR, nullptr);
			t.OutputFramebuffer = CreateFramebuffer(nvrhiDevice, t.Output, nullptr);
			t.OutputDepthFramebuffer = CreateFramebuffer(nvrhiDevice, t.Output, t.Depth);
			if (t.SelectionMask)
				t.MaskFramebuffer = CreateFramebuffer(nvrhiDevice, t.SelectionMask, t.Depth);
			if (t.EntityID)
			{
				t.EntityIDFramebuffer = CreateFramebuffer(nvrhiDevice, t.EntityID, nullptr);
				t.EntityIDDepthFramebuffer = CreateFramebuffer(nvrhiDevice, t.EntityID, t.Depth);
			}

			// Ambient occlusion.
			const uint32_t aoDepthMips = t.AODepth->getDesc().mipLevels;
			for (uint32_t mip = 0; mip < aoDepthMips; mip++)
			{
				t.AODepthFramebuffers[mip] = CreateFramebuffer(nvrhiDevice, t.AODepth, nullptr, mip);
				nvrhi::BindingSetDesc source;
				if (mip == 0)
					source.addItem(SetItem::Texture_SRV(0, t.Depth));
				else
					source.addItem(SetItem::Texture_SRV(0, t.AODepth, nvrhi::Format::UNKNOWN, nvrhi::TextureSubresourceSet(mip - 1, 1, 0, 1)));
				source.addItem(SetItem::PushConstants(0, sizeof(Interop::AODepthConstants)));
				t.AODepthSets[mip] = nvrhiDevice->createBindingSet(source, p.AODepthLayout);
			}
			t.AOTermFramebuffer = CreateFramebuffer(nvrhiDevice, t.AOTerm, nullptr);
			t.AOPongFramebuffer = CreateFramebuffer(nvrhiDevice, t.AOPong, nullptr);
			t.AmbientOcclusionFramebuffer = CreateFramebuffer(nvrhiDevice, t.AmbientOcclusion, nullptr);
			t.GTAOSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
														  .addItem(SetItem::Texture_SRV(0, t.AODepth))
														  .addItem(SetItem::Texture_SRV(1, t.Normals))
														  .addItem(SetItem::Sampler(0, m_Context->GetPointClampSampler()))
														  .addItem(SetItem::PushConstants(0, sizeof(Interop::GTAOConstants))),
				p.GTAOLayout);
			const nvrhi::TextureSubresourceSet depthMip0(0, 1, 0, 1);
			const auto filterSet = [&](nvrhi::ITexture* source) {
				return nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
														 .addItem(SetItem::Texture_SRV(0, source))
														 .addItem(SetItem::Texture_SRV(1, t.AODepth, nvrhi::Format::UNKNOWN, depthMip0))
														 .addItem(SetItem::Texture_SRV(2, t.Depth))
														 .addItem(SetItem::PushConstants(0, sizeof(Interop::AOFilterConstants))),
					p.AOFilterLayout);
			};
			t.DenoiseTermSet = filterSet(t.AOTerm);
			t.DenoisePongSet = filterSet(t.AOPong);

			// Bloom.
			for (uint32_t mip = 0; mip < t.BloomMips; mip++)
			{
				t.BloomFramebuffers.push_back(CreateFramebuffer(nvrhiDevice, t.Bloom, nullptr, mip));
				nvrhi::BindingSetDesc down;
				if (mip == 0)
					down.addItem(SetItem::Texture_SRV(0, t.HDR));
				else
					down.addItem(SetItem::Texture_SRV(0, t.Bloom, nvrhi::Format::UNKNOWN, nvrhi::TextureSubresourceSet(mip - 1, 1, 0, 1)));
				down.addItem(SetItem::StructuredBuffer_SRV(1, m_ExposureBuffer)).addItem(SetItem::Sampler(0, m_Context->GetLinearClampSampler())).addItem(SetItem::PushConstants(0, sizeof(Interop::BloomConstants)));
				t.BloomDownSets.push_back(nvrhiDevice->createBindingSet(down, p.BloomLayout));

				nvrhi::BindingSetDesc up;
				const uint32_t sourceMip = std::min(mip + 1, t.BloomMips - 1);
				up.addItem(SetItem::Texture_SRV(0, t.Bloom, nvrhi::Format::UNKNOWN, nvrhi::TextureSubresourceSet(sourceMip, 1, 0, 1)))
					.addItem(SetItem::StructuredBuffer_SRV(1, m_ExposureBuffer))
					.addItem(SetItem::Sampler(0, m_Context->GetLinearClampSampler()))
					.addItem(SetItem::PushConstants(0, sizeof(Interop::BloomConstants)));
				t.BloomUpSets.push_back(nvrhiDevice->createBindingSet(up, p.BloomLayout));
			}

			t.HistogramSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
															   .addItem(SetItem::Texture_SRV(0, t.HDR))
															   .addItem(SetItem::RawBuffer_UAV(0, m_HistogramBuffer))
															   .addItem(SetItem::PushConstants(0, sizeof(Interop::HistogramConstants))),
				p.HistogramLayout);
			t.CompositeSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
															   .addItem(SetItem::Texture_SRV(0, t.HDR))
															   .addItem(SetItem::Texture_SRV(1, t.Bloom, nvrhi::Format::UNKNOWN, nvrhi::TextureSubresourceSet(0, 1, 0, 1)))
															   .addItem(SetItem::StructuredBuffer_SRV(2, m_ExposureBuffer))
															   .addItem(SetItem::Sampler(0, m_Context->GetLinearClampSampler()))
															   .addItem(SetItem::PushConstants(0, sizeof(Interop::CompositeConstants))),
				p.CompositeLayout);
			t.FXAASet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
														  .addItem(SetItem::Texture_SRV(0, t.LDR))
														  .addItem(SetItem::Sampler(0, m_Context->GetLinearClampSampler()))
														  .addItem(SetItem::PushConstants(0, sizeof(Interop::FXAAConstants))),
				p.FXAALayout);
			if (t.SelectionMask)
			{
				t.OutlineSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
																 .addItem(SetItem::Texture_SRV(0, t.SelectionMask))
																 .addItem(SetItem::PushConstants(0, sizeof(Interop::OutlineConstants))),
					p.OutlineLayout);
			}
			t.BlitSet = nvrhiDevice->createBindingSet(nvrhi::BindingSetDesc()
														  .addItem(SetItem::Texture_SRV(0, t.Output))
														  .addItem(SetItem::Sampler(0, m_Context->GetLinearClampSampler()))
														  .addItem(SetItem::PushConstants(0, sizeof(Interop::BlitConstants))),
				p.BlitLayout);

			bool framebuffers = t.PrepassFramebuffer && t.ForwardFramebuffer && t.LDRFramebuffer && t.OutputFramebuffer && t.OutputDepthFramebuffer && t.AOTermFramebuffer && t.AOPongFramebuffer && t.AmbientOcclusionFramebuffer;
			framebuffers = framebuffers && (!t.SelectionMask || (t.MaskFramebuffer && t.OutlineSet)) && (!t.EntityID || (t.EntityIDFramebuffer && t.EntityIDDepthFramebuffer));
			for (uint32_t mip = 0; mip < aoDepthMips; mip++)
				framebuffers = framebuffers && t.AODepthFramebuffers[mip] && t.AODepthSets[mip];
			for (uint32_t mip = 0; mip < t.BloomMips; mip++)
				framebuffers = framebuffers && t.BloomFramebuffers[mip] && t.BloomDownSets[mip] && t.BloomUpSets[mip];
			created = framebuffers && t.GTAOSet && t.DenoiseTermSet && t.DenoisePongSet && t.HistogramSet && t.CompositeSet && t.FXAASet && t.BlitSet;
		});
		if (!created)
		{
			MP_CORE_ERROR("SceneRenderer '{}': the {}x{} render targets could not be created", m_Specification.DebugName, width, height);
			return;
		}
		m_Targets = std::move(targets);
		m_Output = m_Targets->Output;
	}

	nvrhi::IBindingSet* SceneRenderer::GetTextBindingSet(const GpuFont& font)
	{
		if (const auto found = m_TextSets.find(font.Atlas.Get()); found != m_TextSets.end())
		{
			found->second.LastUsedFrame = m_FrameIndex;
			return found->second.Set;
		}
		nvrhi::BindingSetHandle set;
		RunGpuWork(m_Context->GetDevice(), "SceneRenderer::GetTextBindingSet", [&]() {
			set = m_Context->GetNvrhiDevice()->createBindingSet(nvrhi::BindingSetDesc()
																	.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_ViewBuffer))
																	.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, m_GlyphBuffer))
																	.addItem(nvrhi::BindingSetItem::Texture_SRV(1, font.Atlas))
																	.addItem(nvrhi::BindingSetItem::Sampler(0, m_Context->GetLinearClampSampler()))
																	.addItem(nvrhi::BindingSetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::TextDrawConstants))),
				m_Pipelines->TextLayout);
		});
		if (set)
			m_TextSets.emplace(font.Atlas.Get(), TextBindingSet{ set, m_FrameIndex });
		return set;
	}

	bool SceneRenderer::EnsureBufferCapacity(nvrhi::BufferHandle& buffer, uint32_t& capacity, uint32_t required, uint32_t stride, const char* label)
	{
		if (buffer && capacity >= required)
			return true;
		uint32_t newCapacity = std::max(capacity, 256u);
		while (newCapacity < required)
			newCapacity *= 2;
		nvrhi::BufferHandle created = m_Context->GetDevice().CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} {}", m_Specification.DebugName, label), stride, newCapacity));
		if (!created)
			return false;
		buffer = created;
		capacity = newCapacity;
		return true;
	}

	bool SceneRenderer::CreateInstanceBindingSets()
	{
		if (m_InstanceSetsGeneration == m_InstanceBuffersGeneration && m_ShadowSet && m_ViewLiteSet && m_OverlayViewSet)
			return true;
		using SetItem = nvrhi::BindingSetItem;
		nvrhi::BindingSetHandle shadow;
		nvrhi::BindingSetHandle viewLite;
		nvrhi::BindingSetHandle overlay;
		RunGpuWork(m_Context->GetDevice(), "SceneRenderer::CreateInstanceBindingSets", [&]() {
			nvrhi::IDevice* device = m_Context->GetNvrhiDevice();
			shadow = device->createBindingSet(nvrhi::BindingSetDesc()
												  .addItem(SetItem::StructuredBuffer_SRV(InstanceBufferSlot, m_InstanceBuffer))
												  .addItem(SetItem::StructuredBuffer_SRV(InstanceIndexBufferSlot, m_InstanceIndexBuffer))
												  .addItem(SetItem::PushConstants(0, sizeof(Interop::ShadowDrawConstants))),
				m_Context->GetShadowLayout());
			viewLite = device->createBindingSet(nvrhi::BindingSetDesc()
													.addItem(SetItem::ConstantBuffer(0, m_ViewBuffer))
													.addItem(SetItem::StructuredBuffer_SRV(InstanceBufferSlot, m_InstanceBuffer))
													.addItem(SetItem::StructuredBuffer_SRV(InstanceIndexBufferSlot, m_InstanceIndexBuffer))
													.addItem(SetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::DrawConstants))),
				m_Context->GetViewLiteLayout());
			overlay = device->createBindingSet(nvrhi::BindingSetDesc()
												   .addItem(SetItem::ConstantBuffer(0, m_ViewBuffer))
												   .addItem(SetItem::StructuredBuffer_SRV(InstanceBufferSlot, m_InstanceBuffer))
												   .addItem(SetItem::StructuredBuffer_SRV(InstanceIndexBufferSlot, m_InstanceIndexBuffer))
												   .addItem(SetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::OverlayDrawConstants))),
				m_Pipelines->OverlayMeshLayout);
		});
		if (!shadow || !viewLite || !overlay)
			return false;
		m_ShadowSet = shadow;
		m_ViewLiteSet = viewLite;
		m_OverlayViewSet = overlay;
		m_InstanceSetsGeneration = m_InstanceBuffersGeneration;
		return true;
	}

	void SceneRenderer::UpdateViewBindingSet(const GpuEnvironment* environment)
	{
		const Targets& t = *m_Targets;
		const uint64_t environmentGeneration = environment ? environment->Generation : 0;
		if (m_ViewSet && m_ViewSetEnvironment == environmentGeneration && m_ViewSetTargetsGeneration == t.Generation && m_ViewSetInstanceGeneration == m_InstanceBuffersGeneration)
			return;

		nvrhi::ITexture* prefiltered = environment ? environment->Lighting.Prefiltered.Get() : m_Context->GetBlackCube();
		nvrhi::ITexture* radiance = environment ? environment->Lighting.Radiance.Get() : m_Context->GetBlackCube();
		nvrhi::IBuffer* sh = environment ? environment->Lighting.SH.Get() : m_Context->GetZeroSHBuffer();
		using SetItem = nvrhi::BindingSetItem;
		nvrhi::BindingSetDesc desc;
		desc.addItem(SetItem::ConstantBuffer(0, m_ViewBuffer))
			.addItem(SetItem::StructuredBuffer_SRV(0, m_LightBuffer))
			.addItem(SetItem::Texture_SRV(1, m_Context->GetCascadeShadowMap(), nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::Texture2DArray))
			.addItem(SetItem::Texture_SRV(2, m_Context->GetSpotShadowAtlas()))
			.addItem(SetItem::Texture_SRV(3, m_Context->GetPointShadowCubes(), nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::TextureCubeArray))
			.addItem(SetItem::StructuredBuffer_SRV(4, m_ShadowBuffer))
			.addItem(SetItem::Texture_SRV(5, prefiltered, nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::TextureCube))
			.addItem(SetItem::StructuredBuffer_SRV(6, sh))
			.addItem(SetItem::Texture_SRV(7, t.AmbientOcclusion))
			.addItem(SetItem::Texture_SRV(8, radiance, nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::TextureCube))
			.addItem(SetItem::StructuredBuffer_SRV(InstanceBufferSlot, m_InstanceBuffer))
			.addItem(SetItem::StructuredBuffer_SRV(InstanceIndexBufferSlot, m_InstanceIndexBuffer))
			.addItem(SetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::DrawConstants)));
		RunGpuWork(m_Context->GetDevice(), "SceneRenderer::UpdateViewBindingSet", [&]() {
			m_ViewSet = m_Context->GetNvrhiDevice()->createBindingSet(desc, m_Context->GetViewLayout());
		});
		m_ViewSetEnvironment = environmentGeneration;
		m_ViewSetTargetsGeneration = t.Generation;
		m_ViewSetInstanceGeneration = m_InstanceBuffersGeneration;
	}

	bool SceneRenderer::Render(Scene& scene, const SceneRendererOptions& options)
	{
		const Entity cameraEntity = scene.GetPrimaryCameraEntity();
		const WorldTransformComponent* world = cameraEntity ? cameraEntity.TryGetComponent<WorldTransformComponent>() : nullptr;
		if (!world)
			return RenderCanvasesOnly(scene, options);
		const float aspect = m_Specification.Height > 0 ? static_cast<float>(m_Specification.Width) / static_cast<float>(m_Specification.Height) : 1.0f;
		return Render(scene, RenderCamera::FromComponent(cameraEntity.GetComponent<CameraComponent>(), world->Matrix, aspect), options);
	}

	bool SceneRenderer::Render(Scene& scene, const RenderCamera& camera, const SceneRendererOptions& options)
	{
		const ProfileScope viewScope(m_ProfilePass->Cpu);

		if (!m_Ready || m_Context->GetDevice().IsLost())
			return false;
		if (m_Specification.Width == 0 || m_Specification.Height == 0)
			return false;
		if (!EnsureTargets())
			return false;

		RenderCamera viewCamera = camera;
		viewCamera.AspectRatio = static_cast<float>(m_Specification.Width) / static_cast<float>(m_Specification.Height);
		viewCamera.UpdateProjection();
		const bool rendered = RenderInternal(scene, viewCamera, options);
		// Pick results are delivered after the frame: callbacks may change what `options` points to.
		PollPicks();
		return rendered;
	}

	void SceneRenderer::ClearTargets()
	{
		// NVRHI's clears keep no reference to their texture, and these frames draw nothing into it: without the
		// state calls (which do), a resize right after one destroyed images the GPU still used.
		m_CommandList->setTextureState(m_Targets->Output, nvrhi::AllSubresources, nvrhi::ResourceStates::CopyDest);
		m_CommandList->clearTextureFloat(m_Targets->Output, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		if (m_Targets->EntityID)
		{
			m_CommandList->setTextureState(m_Targets->EntityID, nvrhi::AllSubresources, nvrhi::ResourceStates::CopyDest);
			m_CommandList->clearTextureUInt(m_Targets->EntityID, nvrhi::AllSubresources, 0);
		}
	}

	void SceneRenderer::ClearOutput()
	{
		if (!m_Ready || m_Specification.Width == 0 || m_Specification.Height == 0 || !EnsureTargets())
			return;
		GraphicsDevice& device = m_Context->GetDevice();
		const bool recorded = RunGpuWork(device, "SceneRenderer::ClearOutput", [&]() {
			m_CommandList->open();
			ClearTargets();
			m_CommandList->close();
		});
		if (recorded)
			device.ExecuteCommandList(m_CommandList);
		m_RenderScene.Clear();
	}

	bool SceneRenderer::RenderCanvasesOnly(Scene& scene, const SceneRendererOptions& options)
	{
		const ProfileScope viewScope(m_ProfilePass->Cpu);
		if (!m_Renderer2D || options.UI != UIRenderMode::Screen || !m_Ready || m_Specification.Width == 0 || m_Specification.Height == 0 || !EnsureTargets())
		{
			ClearOutput();
			return false;
		}
		RenderResourceCache& resources = m_Context->GetResources();
		resources.BeginFrame();
		m_RenderScene.Clear();
		m_Stats = {};
		m_Stats.FrameIndex = m_FrameIndex;
		const glm::uvec2 viewport(m_Specification.Width, m_Specification.Height);
		const glm::uvec2 screen = options.UIScreenSize.x > 0 && options.UIScreenSize.y > 0 ? options.UIScreenSize : viewport;
		m_Renderer2D->BeginFrame();
		m_Renderer2D->PrepareUI(scene, screen, Renderer2D::MakeScreenToClip(screen));
		resources.Flush();

		GraphicsDevice& device = m_Context->GetDevice();
		GpuProfiler* gpu = GetGpuProfiler();
		const bool recorded = RunGpuWork(device, "SceneRenderer::RenderCanvasesOnly", [&]() {
			m_CommandList->open();
			m_CommandList->beginMarker(m_Specification.DebugName.c_str());
			const bool timed = gpu && gpu->BeginPass(m_CommandList, m_ProfilePass->Gpu);
			ClearTargets();
			m_Renderer2D->Upload(m_CommandList);
			m_Renderer2D->RenderUI(m_CommandList, m_Targets->OutputFramebuffer);
			if (timed)
				gpu->EndPass(m_CommandList);
			m_CommandList->endMarker();
			m_CommandList->close();
		});
		if (!recorded)
			return false;
		device.ExecuteCommandList(m_CommandList);
		m_Stats.Renderer2D = m_Renderer2D->GetStats();
		m_Stats.DrawCalls = m_Stats.Renderer2D.UIBatches;
		m_Stats.Instancing = Renderer::GetRenderSettings().Instancing;
		if (m_Specification.GameView)
			Renderer::SetGameStats(m_Stats);
		m_FrameIndex++;
		return m_Renderer2D->HasUI();
	}

	bool SceneRenderer::RenderInternal(Scene& scene, const RenderCamera& camera, const SceneRendererOptions& options)
	{
		RenderResourceCache& resources = m_Context->GetResources();
		resources.BeginFrame();
		m_Camera = camera;
		m_Stats = {};
		m_Stats.FrameIndex = m_FrameIndex;

		// --- CPU: extraction and per-frame data ---
		RenderSceneSettings sceneSettings;
		sceneSettings.MaxLights = m_Specification.Settings.MaxLights;
		sceneSettings.MaxSpotShadows = RendererContext::MaxSpotShadows;
		sceneSettings.MaxPointShadows = m_Context->GetSpecification().MaxPointShadows;
		sceneSettings.SpotShadowResolution = m_Context->GetSpecification().SpotAtlasResolution / RendererContext::SpotAtlasTilesPerRow;
		sceneSettings.PointShadowResolution = m_Context->GetSpecification().PointShadowResolution;
		sceneSettings.Shadows = m_Specification.Settings.Shadows;
		sceneSettings.CollectEditorItems = options.Icons || options.CameraFrustums || options.LightGizmos;
		sceneSettings.LODBias = Renderer::GetRenderSettings().LODBias;
		sceneSettings.MaximumLODLevel = Renderer::GetRenderSettings().MaximumLODLevel;
		sceneSettings.MaterialOverrides = options.MaterialOverrides;
		if (m_Skinning)
			m_Skinning->BeginFrame();
		m_RenderScene.Extract(scene, camera, resources, sceneSettings, m_Skinning.get());
		if (m_Skinning)
			m_Skinning->EndExtraction();

		const SkyLightComponent* skyLight = m_RenderScene.GetSkyLight();
		m_Environment = skyLight ? resources.GetEnvironment(skyLight->Environment) : nullptr;
		m_PostProcess = m_RenderScene.GetPostProcess() ? *m_RenderScene.GetPostProcess() : PostProcessComponent();
		PrepareViewConstants(camera, options, m_Environment);
		PrepareText(scene, options);
		PrepareLines(scene, options);
		if (m_Renderer2D)
		{
			m_Renderer2D->PrepareSprites(scene, m_RenderScene, camera);
			const glm::uvec2 viewport(m_Specification.Width, m_Specification.Height);
			const glm::uvec2 screen = options.UIScreenSize.x > 0 && options.UIScreenSize.y > 0 ? options.UIScreenSize : viewport;
			if (options.UI == UIRenderMode::Screen)
			{
				// Laid out at the size the UI hit-tests at and stretched over the viewport: on HiDPI displays
				// the window's screen coordinates (Input.mousePosition) are not its back buffer's pixels.
				m_Renderer2D->PrepareUI(scene, screen, Renderer2D::MakeScreenToClip(screen));
			}
			else if (options.UI == UIRenderMode::World)
			{
				m_Renderer2D->PrepareUI(scene, screen, camera.GetViewProjection() * Renderer2D::MakeCanvasToWorld(screen));
			}
			else
			{
				m_Renderer2D->ClearUI();
			}
		}
		if (m_Particles)
			m_Particles->Prepare(scene, m_RenderScene, camera);
		if (!PrepareInstances(scene, options))
			return false;

		// Uploads of assets used this frame run before the frame's commands.
		resources.Flush();
		UpdateViewBindingSet(m_Environment);
		if (!m_ViewSet)
			return false;

		// --- GPU ---
		GraphicsDevice& device = m_Context->GetDevice();
		GpuProfiler* gpu = GetGpuProfiler();
		const bool recorded = RunGpuWork(device, "SceneRenderer::Render", [&]() {
			MP_PROFILE_SCOPE("Record Commands");
			m_CommandList->open();
			m_CommandList->beginMarker(m_Specification.DebugName.c_str());
			// The whole view on the GPU; the passes below nest in it. Ended before the marker and close().
			const bool timed = gpu && gpu->BeginPass(m_CommandList, m_ProfilePass->Gpu);
			UploadFrameData(options);
			// Skinned vertices first: every pass below draws them.
			if (m_Skinning)
				m_Skinning->Record(m_CommandList, m_RenderScene.GetSkinMatrices(), m_RenderScene.GetSkinningJobs());
			ShadowPass();
			PrepassPass();
			OverridePickPass();
			IconPickPass(options);
			if (options.ServePicks)
				PickCopyPass();
			AmbientOcclusionPass();
			ForwardPass();
			SkyboxPass();
			TransparentPass();
			if (m_Renderer2D)
				m_Renderer2D->RenderSprites(m_CommandList, m_Targets->ForwardFramebuffer);
			ExposurePass(options);
			BloomPass();
			CompositePass();
			OverlayPass(options);
			if (timed)
				gpu->EndPass(m_CommandList);
			m_CommandList->endMarker();
			m_CommandList->close();
		});
		if (!recorded)
			return false;
		device.ExecuteCommandList(m_CommandList);
		SubmitPicks();
		// Moved out first: a callback may render again, which refills the list.
		std::vector<PickResultCallback> rejected;
		rejected.swap(m_RejectedPicks);
		for (PickResultCallback& callback : rejected)
			callback(std::nullopt);

		m_DebugDrawList.Clear();
		if (m_Renderer2D)
		{
			m_Stats.Renderer2D = m_Renderer2D->GetStats();
			m_Stats.DrawCalls += m_Stats.Renderer2D.SpriteBatches + m_Stats.Renderer2D.UIBatches;
		}
		if (m_Particles)
		{
			m_Stats.Particles = m_Particles->GetStats();
			m_Stats.DrawCalls += m_Stats.Particles.Draws;
		}
		m_Stats.Scene = m_RenderScene.GetStats();
		m_Stats.Lights = m_Stats.Scene.Lights;
		if (m_Specification.GameView)
			Renderer::SetGameStats(m_Stats);
		m_FrameIndex++;
		return true;
	}

	void SceneRenderer::BlitOutput(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer)
	{
		if (!m_Ready || !m_Targets || !framebuffer)
			return;
		const nvrhi::FramebufferInfoEx& info = framebuffer->getFramebufferInfo();
		if (info.colorFormats.empty())
			return;
		PipelineKey key;
		key.VertexShader = m_Pipelines->FullscreenVS;
		key.PixelShader = m_Pipelines->BlitPS;
		key.BindingLayouts[0] = m_Pipelines->BlitLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.ColorFormats[0] = info.colorFormats[0];
		Interop::BlitConstants constants = {};
		// An sRGB target encodes on write: hand it linear values (mode 4 decodes the output).
		constants.Mode = nvrhi::getFormatInfo(info.colorFormats[0]).isSRGB ? 4u : 0u;
		RunGpuWork(m_Context->GetDevice(), "SceneRenderer::BlitOutput", [&]() {
			DrawFullscreenPass(commandList, m_Context->GetPipelines().Get(key), framebuffer, m_Targets->BlitSet, &constants, sizeof(constants));
		});
	}

	// --- Readback --------------------------------------------------------------------------------------

	std::optional<std::vector<uint8_t>> SceneRenderer::ReadPixels()
	{
		if (!m_Ready || !m_Targets)
			return std::nullopt;
		std::optional<TextureReadback> readback = m_Context->GetDevice().ReadbackTexture(m_Targets->Output);
		if (!readback)
			return std::nullopt;
		Result<std::vector<uint8_t>> pixels = readback->ToRGBA8();
		if (!pixels)
		{
			MP_CORE_ERROR("SceneRenderer '{}': cannot convert the output: {}", m_Specification.DebugName, pixels.GetError());
			return std::nullopt;
		}
		// Images are opaque whatever the last pass left in alpha (the LDR target carries luma there).
		std::vector<uint8_t> result = std::move(*pixels);
		for (size_t index = 3; index < result.size(); index += 4)
			result[index] = 255;
		return result;
	}

	Result<std::vector<uint8_t>> SceneRenderer::EncodePNG(std::span<const uint8_t> rgba, uint32_t width, uint32_t height)
	{
		if (width == 0 || height == 0 || rgba.size() < static_cast<size_t>(width) * height * 4)
			return Error("the image is empty or smaller than {}x{} RGBA8", width, height);
		if (width > static_cast<uint32_t>(std::numeric_limits<int>::max() / 4) || height > static_cast<uint32_t>(std::numeric_limits<int>::max()))
			return Error("the image is too large for PNG encoding");
		std::vector<uint8_t> bytes;
		const int stride = static_cast<int>(width) * 4;
		if (stbi_write_png_to_func(AppendPngBytes, &bytes, static_cast<int>(width), static_cast<int>(height), 4, rgba.data(), stride) == 0)
			return Error("PNG encoding failed");
		return bytes;
	}

	Result<void> SceneRenderer::SaveScreenshot(const std::filesystem::path& path)
	{
		MP_PROFILE_FUNCTION();

		if (!m_Ready || !m_Targets)
			return Error("the renderer has no image to save (render a frame first)");
		std::optional<std::vector<uint8_t>> pixels = ReadPixels();
		if (!pixels)
			return Error("reading the image back from the GPU failed");
		Result<std::vector<uint8_t>> png = EncodePNG(*pixels, m_Targets->Width, m_Targets->Height);
		if (!png)
			return Error(png.GetError());
		if (Result<void> written = FileSystem::WriteBinaryAtomic(path, *png); !written)
			return Error("cannot write '{}': {}", path.generic_string(), written.GetError());
		return {};
	}

	// --- Picking ---------------------------------------------------------------------------------------

	void SceneRenderer::RequestPick(uint32_t x, uint32_t y, PickCallback callback)
	{
		if (!callback)
			return;
		auto entityOnly = [callback = std::move(callback)](std::optional<PickResult> result) { callback(result ? std::optional<UUID>(result->Entity) : std::nullopt); };
		RequestPickResult(x, y, std::move(entityOnly));
	}

	void SceneRenderer::RequestPickResult(uint32_t x, uint32_t y, PickResultCallback callback)
	{
		if (!callback)
			return;
		if (!m_Ready || !m_Specification.EditorView)
		{
			callback(std::nullopt);
			return;
		}
		m_PendingPicks.push_back({ x, y, std::move(callback) });
	}

	std::optional<PickResult> SceneRenderer::ResolvePick(uint32_t pickID, std::span<const UUID> table, std::span<const uint32_t> submeshes)
	{
		if (pickID == 0 || pickID > table.size())
			return std::nullopt;
		PickResult result;
		result.Entity = table[pickID - 1];
		if (pickID <= submeshes.size() && submeshes[pickID - 1] != RenderScene::NoPickSubmesh)
			result.Submesh = submeshes[pickID - 1];
		return result;
	}

	uint32_t SceneRenderer::GetPendingPickCount() const
	{
		uint32_t count = static_cast<uint32_t>(m_PendingPicks.size());
		for (const PickSlot& slot : m_PickSlots)
			count += slot.InFlight ? 1u : 0u;
		return count;
	}

	void SceneRenderer::PickCopyPass()
	{
		const Targets& t = *m_Targets;
		if (!t.EntityID)
			return;
		// Outside the viewport: nothing there. Delivered after recording (callbacks may render).
		for (auto it = m_PendingPicks.begin(); it != m_PendingPicks.end();)
		{
			if (it->X < t.Width && it->Y < t.Height)
			{
				++it;
				continue;
			}
			m_RejectedPicks.push_back(std::move(it->Callback));
			it = m_PendingPicks.erase(it);
		}
		while (!m_PendingPicks.empty())
		{
			PendingPick& request = m_PendingPicks.front();
			const auto free = std::find_if(m_PickSlots.begin(), m_PickSlots.end(), [](const PickSlot& slot) { return !slot.InFlight; });
			if (free == m_PickSlots.end())
				break; // all slots busy: the request waits for a later frame
			static const RenderPassId s_Pass("Pick Copy", ProfileCategory::Editor);
			const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
			m_CommandList->copyTexture(free->Staging, nvrhi::TextureSlice().setWidth(1).setHeight(1), t.EntityID, nvrhi::TextureSlice().setOrigin(request.X, request.Y).setWidth(1).setHeight(1));
			m_Context->GetDevice().RecordTransferToHostBarrier(m_CommandList);
			const std::span<const UUID> table = m_RenderScene.GetPickTable();
			free->PickTable.assign(table.begin(), table.end());
			const std::span<const uint32_t> submeshes = m_RenderScene.GetPickSubmeshes();
			free->PickSubmeshes.assign(submeshes.begin(), submeshes.end());
			free->Callback = std::move(request.Callback);
			free->InFlight = true;
			free->Submitted = false;
			m_PendingPicks.pop_front();
		}
	}

	void SceneRenderer::SubmitPicks()
	{
		RunGpuWork(m_Context->GetDevice(), "SceneRenderer::SubmitPicks", [&]() {
			for (PickSlot& slot : m_PickSlots)
			{
				if (slot.InFlight && !slot.Submitted)
				{
					m_Context->GetNvrhiDevice()->setEventQuery(slot.Query, nvrhi::CommandQueue::Graphics);
					slot.Submitted = true;
				}
			}
		});
	}

	void SceneRenderer::PollPicks()
	{
		if (!m_Ready)
			return;
		GraphicsDevice& device = m_Context->GetDevice();
		for (PickSlot& slot : m_PickSlots)
		{
			if (!slot.InFlight || !slot.Submitted)
				continue;
			bool finished = false;
			uint32_t pickID = 0;
			RunGpuWork(device, "SceneRenderer::PollPicks", [&]() {
				nvrhi::IDevice* nvrhiDevice = device.GetDevice();
				if (!nvrhiDevice->pollEventQuery(slot.Query))
					return;
				finished = true;
				size_t rowPitch = 0;
				const void* data = nvrhiDevice->mapStagingTexture(slot.Staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &rowPitch);
				if (data)
				{
					std::memcpy(&pickID, data, sizeof(pickID));
					nvrhiDevice->unmapStagingTexture(slot.Staging);
				}
				nvrhiDevice->resetEventQuery(slot.Query);
			});
			if (!finished)
				continue;
			const std::optional<PickResult> result = ResolvePick(pickID, slot.PickTable, slot.PickSubmeshes);
			PickResultCallback callback = std::move(slot.Callback);
			slot.Callback = nullptr;
			slot.InFlight = false;
			slot.Submitted = false;
			callback(result);
		}
	}

	std::optional<UUID> SceneRenderer::PickEntity(uint32_t x, uint32_t y)
	{
		const std::optional<PickResult> result = PickAt(x, y);
		return result ? std::optional<UUID>(result->Entity) : std::nullopt;
	}

	std::optional<PickResult> SceneRenderer::PickAt(uint32_t x, uint32_t y)
	{
		if (!m_Ready || !m_Targets || !m_Targets->EntityID || x >= m_Targets->Width || y >= m_Targets->Height)
			return std::nullopt;
		std::optional<TextureReadback> readback = m_Context->GetDevice().ReadbackTexture(m_Targets->EntityID, nvrhi::TextureSlice().setOrigin(x, y).setWidth(1).setHeight(1));
		if (!readback || readback->Pixels.size() < sizeof(uint32_t))
			return std::nullopt;
		uint32_t pickID = 0;
		std::memcpy(&pickID, readback->Pixels.data(), sizeof(pickID));
		return ResolvePick(pickID, m_RenderScene.GetPickTable(), m_RenderScene.GetPickSubmeshes());
	}

}
