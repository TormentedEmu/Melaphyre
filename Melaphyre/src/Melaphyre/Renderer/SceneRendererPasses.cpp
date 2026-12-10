#include "mppch.h"
#include "SceneRenderer.h"

#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/RendererContext.h"
#include "Melaphyre/Renderer/SceneRendererInternal.h"

#include "ShaderInterop/DrawConstants.h"
#include "ShaderInterop/FrameConstants.h"
#include "ShaderInterop/PassConstants.h"

// The scene passes of SceneRenderer (Docs/Design/SceneRenderer.md §11, passes 0-7).

namespace Melaphyre {

	namespace {

		nvrhi::RasterCullMode CullModeFor(const GpuMaterial& material)
		{
			return material.DoubleSided ? nvrhi::RasterCullMode::None : nvrhi::RasterCullMode::Back;
		}

		// The forward pixel shader of a material: its surface shader's program, else the engine's
		// permutation (Docs/Design/Materials.md §3.1). `burley` is 0 or 3 (the engine array's offset).
		nvrhi::IShader* ForwardPixelShader(const std::array<nvrhi::ShaderHandle, 9>& engine, const GpuMaterial& material, uint32_t alphaMode, uint32_t burley)
		{
			const bool unlit = material.ShadingModel == MaterialShadingModel::Unlit;
			if (material.Surface)
			{
				const uint32_t first = unlit ? static_cast<uint32_t>(SurfaceProgram::ForwardUnlitOpaque) : (burley != 0 ? static_cast<uint32_t>(SurfaceProgram::ForwardLitOpaqueBurley) : static_cast<uint32_t>(SurfaceProgram::ForwardLitOpaque));
				return material.Surface->Get(static_cast<SurfaceProgram>(first + alphaMode));
			}
			return unlit ? engine[6 + alphaMode] : engine[alphaMode + burley];
		}

		void SetMeshBuffers(nvrhi::GraphicsState& state, const GpuMesh& mesh, bool positionsOnly)
		{
			state.addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(mesh.Positions).setSlot(0).setOffset(0));
			if (!positionsOnly)
				state.addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(mesh.Attributes).setSlot(1).setOffset(0));
			state.setIndexBuffer(nvrhi::IndexBufferBinding().setBuffer(mesh.Indices).setFormat(mesh.IndexFormat).setOffset(0));
		}

		nvrhi::DrawArguments SubmeshArguments(const GpuSubmesh& submesh)
		{
			return nvrhi::DrawArguments().setVertexCount(submesh.IndexCount).setStartIndexLocation(submesh.IndexOffset).setStartVertexLocation(submesh.BaseVertex);
		}

		glm::vec3 LinearColor(const glm::vec4& color)
		{
			return glm::vec3(ColorSpace::SrgbToLinear(std::clamp(color.r, 0.0f, 1.0f)), ColorSpace::SrgbToLinear(std::clamp(color.g, 0.0f, 1.0f)), ColorSpace::SrgbToLinear(std::clamp(color.b, 0.0f, 1.0f)));
		}

	}

	void SceneRenderer::PrepareViewConstants(const RenderCamera& camera, const SceneRendererOptions& options, const GpuEnvironment* environment)
	{
		const SceneRendererSettings& settings = m_Specification.Settings;
		const RendererSpecification& shared = m_Context->GetSpecification();
		Interop::ViewConstants& view = m_ViewConstants;
		view = {};
		view.View = camera.View;
		view.Projection = camera.Projection;
		view.ViewProjection = camera.GetViewProjection();
		view.InverseView = glm::inverse(camera.View);
		view.InverseProjection = glm::inverse(camera.Projection);
		view.InverseViewProjection = glm::inverse(view.ViewProjection);
		view.CameraPosition = camera.Position;
		view.NearClip = camera.NearClip;
		view.ViewportSize = glm::vec2(static_cast<float>(m_Specification.Width), static_cast<float>(m_Specification.Height));
		view.InvViewportSize = 1.0f / view.ViewportSize;
		view.DepthUnpack = camera.GetDepthUnpack();
		view.LightCount = static_cast<uint32_t>(m_RenderScene.GetLights().size());
		view.ShadowedDirectionalLight = m_RenderScene.GetShadowedDirectionalLight();
		view.DebugView = static_cast<uint32_t>(options.DebugView);

		const SkyLightComponent* skyLight = m_RenderScene.GetSkyLight();
		m_AOEnabled = m_PostProcess.SSAOEnabled && m_PostProcess.SSAOIntensity > 0.0f && m_PostProcess.SSAORadius > 0.0f;
		m_SkyboxVisible = environment && skyLight && skyLight->ShowSkybox && camera.ClearMode == CameraClearMode::Skybox;

		uint32_t flags = 0;
		if (camera.Orthographic)
			flags |= Interop::ViewFlagOrthographic;
		if (settings.Shadows)
			flags |= Interop::ViewFlagShadows;
		if (environment)
			flags |= Interop::ViewFlagEnvironment;
		if (m_AOEnabled)
			flags |= Interop::ViewFlagAmbientOcclusion;
		if (m_Specification.EditorView)
			flags |= Interop::ViewFlagEditor;
		view.ViewFlags = flags;

		view.EnvironmentIntensity = skyLight && std::isfinite(skyLight->Intensity) ? std::max(skyLight->Intensity, 0.0f) : 0.0f;
		view.EnvironmentRotation = skyLight && std::isfinite(skyLight->Rotation) ? glm::radians(skyLight->Rotation) : 0.0f;
		view.PrefilteredMipCount = environment ? static_cast<float>(environment->Lighting.PrefilteredMipCount) : 1.0f;
		view.SkyboxBlur = skyLight && std::isfinite(skyLight->SkyboxBlur) ? std::clamp(skyLight->SkyboxBlur, 0.0f, 1.0f) : 0.0f;
		if (const FogComponent* fog = m_RenderScene.GetFog())
		{
			const auto number = [](float value, float minimum, float maximum) { return std::isfinite(value) ? std::clamp(value, minimum, maximum) : minimum; };
			for (int channel = 0; channel < 3; channel++)
				view.FogColor[channel] = ColorSpace::SrgbToLinear(number(fog->Color[channel], 0.0f, 1.0f)) * number(fog->Intensity, 0.0f, 1000.0f);
			view.FogDensity = number(fog->Density, 0.0f, 10.0f);
			view.FogHeight = number(fog->Height, -1.0e6f, 1.0e6f);
			view.FogHeightFalloff = number(fog->HeightFalloff, 0.0f, 10.0f);
			view.FogStartDistance = number(fog->StartDistance, 0.0f, 1.0e6f);
			view.FogMaxOpacity = number(fog->MaxOpacity, 0.0f, 1.0f);
			view.FogSkyOpacity = number(fog->SkyOpacity, 0.0f, 1.0f);
		}
		view.AOIntensity = std::isfinite(m_PostProcess.SSAOIntensity) ? std::max(m_PostProcess.SSAOIntensity, 0.0f) : 1.0f;

		// max, then min: the camera's far clip may be closer than twice its near clip.
		const float requestedDistance = std::isfinite(settings.ShadowDistance) ? settings.ShadowDistance : 100.0f;
		const float shadowDistance = std::min(std::max(requestedDistance, camera.NearClip * 2.0f), camera.FarClip);
		view.ShadowDistance = shadowDistance;
		view.CascadeBlendFraction = std::clamp(settings.CascadeBlendFraction, 0.0f, 0.5f);
		view.MaxShadowFilterTexels = std::clamp(settings.MaxShadowFilterTexels, 1.0f, 64.0f);
		const float cascadeResolution = static_cast<float>(m_Context->GetCascadeShadowMap()->getDesc().width);
		const float spotTileResolution = static_cast<float>(shared.SpotAtlasResolution / RendererContext::SpotAtlasTilesPerRow);
		view.ShadowMapParams = glm::vec4(cascadeResolution, 1.0f / cascadeResolution, spotTileResolution, static_cast<float>(shared.PointShadowResolution));

		m_HasCascades = false;
		if (settings.Shadows && view.ShadowedDirectionalLight != Interop::NoShadowedLight)
		{
			const Interop::LightData& light = m_RenderScene.GetLights()[view.ShadowedDirectionalLight];
			m_Cascades = ShadowMath::ComputeCascades(camera, light.Direction, m_RenderScene.GetShadowCasterBounds(), shadowDistance, settings.CascadeSplitLambda, static_cast<uint32_t>(cascadeResolution));
			for (uint32_t cascade = 0; cascade < ShadowMath::CascadeCount; cascade++)
			{
				view.CascadeViewProjection[cascade] = m_Cascades.Cascades[cascade].ViewProjection;
				view.CascadeSplits[cascade] = m_Cascades.Splits[cascade];
				view.CascadeTexelWorldSize[cascade] = m_Cascades.Cascades[cascade].TexelWorldSize;
				view.CascadeDepthRange[cascade] = m_Cascades.Cascades[cascade].DepthRange;
			}
			// The last split is the shadow distance itself.
			view.CascadeSplits[ShadowMath::CascadeCount - 1] = shadowDistance;
			m_HasCascades = true;
		}
		else
		{
			view.ShadowedDirectionalLight = Interop::NoShadowedLight;
		}
		m_Stats.ShadowedLights = (m_HasCascades ? 1u : 0u) + static_cast<uint32_t>(m_RenderScene.GetLocalShadows().size());
	}

	void SceneRenderer::UploadFrameData(const SceneRendererOptions& options)
	{
		static const RenderPassId s_Pass("Uploads", ProfileCategory::Rendering);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		Interop::FrameConstants frame = {};
		frame.Time = std::isfinite(options.Time) ? options.Time : 0.0f;
		frame.DeltaTime = std::isfinite(options.DeltaTime) ? std::max(options.DeltaTime, 0.0f) : 0.0f;
		frame.FrameIndex = static_cast<uint32_t>(m_FrameIndex);
		m_CommandList->writeBuffer(m_FrameBuffer, &frame, sizeof(frame));
		m_CommandList->writeBuffer(m_ViewBuffer, &m_ViewConstants, sizeof(m_ViewConstants));

		const std::span<const Interop::LightData> lights = m_RenderScene.GetLights();
		if (!lights.empty())
			m_CommandList->writeBuffer(m_LightBuffer, lights.data(), lights.size_bytes());
		const std::span<const Interop::ShadowData> shadows = m_RenderScene.GetShadowData();
		if (!shadows.empty())
			m_CommandList->writeBuffer(m_ShadowBuffer, shadows.data(), std::min<size_t>(shadows.size_bytes(), m_ShadowBuffer->getDesc().byteSize));
		if (!m_LineSegments.empty())
			m_CommandList->writeBuffer(m_LineBuffer, m_LineSegments.data(), m_LineSegments.size() * sizeof(Interop::LineSegment));
		if (!m_Glyphs.empty())
			m_CommandList->writeBuffer(m_GlyphBuffer, m_Glyphs.data(), m_Glyphs.size() * sizeof(Interop::TextGlyph));
		// The instance buffers are written once per frame (NVRHI copies the data at recording time, so later
		// frames never race the GPU; Docs/Design/Instancing.md §3.3).
		const std::span<const Interop::InstanceData> instances = m_Instances.GetInstances();
		if (!instances.empty())
			m_CommandList->writeBuffer(m_InstanceBuffer, instances.data(), instances.size_bytes());
		const std::span<const uint32_t> instanceIndices = m_Instances.GetInstanceIndices();
		if (!instanceIndices.empty())
			m_CommandList->writeBuffer(m_InstanceIndexBuffer, instanceIndices.data(), instanceIndices.size_bytes());
		if (m_Renderer2D)
			m_Renderer2D->Upload(m_CommandList);
		if (m_Particles)
			m_Particles->Upload(m_CommandList);
		if (!m_ExposureInitialized)
		{
			const glm::vec4 exposure(0.0f, 1.0f, 0.0f, 0.0f);
			m_CommandList->writeBuffer(m_ExposureBuffer, &exposure, sizeof(exposure));
			m_ExposureInitialized = true;
		}
	}

	// --- Instances -------------------------------------------------------------------------------------

	bool SceneRenderer::PrepareInstances(Scene& scene, const SceneRendererOptions& options)
	{
		MP_PROFILE_FUNCTION();

		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		const bool instancing = Renderer::GetRenderSettings().Instancing;
		m_Stats.Instancing = instancing;
		m_Instances.Begin(items, instancing);
		m_Instances.BuildDepth(items, m_RenderScene.GetOpaqueFrontToBack());
		m_Instances.BuildForward(items, m_RenderScene.GetOpaqueFrontToBack());
		m_ParticleDepths.clear();
		if (m_Particles)
		{
			for (const ParticleBatch& batch : m_Particles->GetBatches())
				m_ParticleDepths.push_back(batch.ViewDepth);
		}
		m_Instances.BuildTransparent(items, m_RenderScene.GetTransparentBackToFront(), m_ParticleDepths);
		PrepareShadowViews();
		PrepareOutline(scene, options);
		m_OverridePickItems.clear();
		if (m_Targets->EntityID)
		{
			for (uint32_t index : m_RenderScene.GetOverriddenItems())
			{
				if (items[index].Visible)
					m_OverridePickItems.push_back(index);
			}
		}
		m_Instances.BuildOverridePick(items, m_OverridePickItems);

		// The buffers grow to the frame's needs; binding sets that reference them are rebuilt.
		const nvrhi::IBuffer* instanceBuffer = m_InstanceBuffer;
		const nvrhi::IBuffer* indexBuffer = m_InstanceIndexBuffer;
		const size_t instanceCount = std::max<size_t>(m_Instances.GetInstances().size(), 1);
		const size_t indexCount = std::max<size_t>(m_Instances.GetInstanceIndices().size(), 1);
		const uint64_t limit = m_Specification.MaxInstanceBufferBytes > 0 ? std::min<uint64_t>(m_Specification.MaxInstanceBufferBytes, MaxStorageBufferBytes) : MaxStorageBufferBytes;
		const bool fits = instanceCount * sizeof(Interop::InstanceData) <= limit && indexCount * sizeof(uint32_t) <= limit;
		const bool allocated = fits && EnsureBufferCapacity(m_InstanceBuffer, m_InstanceCapacity, static_cast<uint32_t>(instanceCount), sizeof(Interop::InstanceData), "Mesh Instances") &&
			EnsureBufferCapacity(m_InstanceIndexBuffer, m_InstanceIndexCapacity, static_cast<uint32_t>(indexCount), sizeof(uint32_t), "Mesh Instance Indices");
		// Binding sets that hold a replaced buffer are rebuilt, also after a frame that then failed.
		if (m_InstanceBuffer.Get() != instanceBuffer || m_InstanceIndexBuffer.Get() != indexBuffer)
			m_InstanceBuffersGeneration++;
		if (!allocated)
		{
			// Once until a frame fits again: a scene over the limit would log every frame.
			if (!m_InstanceLimitReported)
				MP_CORE_ERROR("SceneRenderer '{}': no instance buffers for {} mesh instances and {} instance indices (at most {} bytes each); frames are not rendered until they fit", m_Specification.DebugName, instanceCount, indexCount, limit);
			m_InstanceLimitReported = true;
			return false;
		}
		m_InstanceLimitReported = false;
		return CreateInstanceBindingSets();
	}

	void SceneRenderer::PrepareShadowViews()
	{
		m_CascadeShadowViews.fill(NoShadowView);
		m_LocalShadowViews.clear();
		if (!m_Specification.Settings.Shadows || m_RenderScene.GetShadowCasters().empty())
			return;
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		m_Instances.SortShadowCasters(items, m_RenderScene.GetShadowCasters());
		if (m_HasCascades)
		{
			for (uint32_t cascade = 0; cascade < ShadowMath::CascadeCount; cascade++)
				m_CascadeShadowViews[cascade] = m_Instances.BuildShadowView(items, Frustum::FromMatrix(m_Cascades.Cascades[cascade].ViewProjection), nullptr, 0.0f);
		}

		const std::span<const Interop::ShadowData> shadowData = m_RenderScene.GetShadowData();
		const uint32_t pointSlices = m_Context->GetPointShadowCubes()->getDesc().arraySize;
		for (const LocalShadow& shadow : m_RenderScene.GetLocalShadows())
		{
			if (shadow.Type == LightType::Spot)
			{
				m_LocalShadowViews.push_back(m_Instances.BuildShadowView(items, Frustum::FromMatrix(shadowData[shadow.ShadowIndex].ViewProjection), &shadow.Position, shadow.Range));
				continue;
			}
			// A point light's six faces are consecutive views; the first is recorded.
			uint32_t first = NoShadowView;
			for (uint32_t face = 0; face < 6 && shadow.Slot * 6 + face < pointSlices; face++)
			{
				const uint32_t view = m_Instances.BuildShadowView(items, Frustum::FromMatrix(ShadowMath::MakePointShadowFaceMatrix(shadow.Position, face, shadow.Range)), &shadow.Position, shadow.Range);
				if (face == 0)
					first = view;
			}
			m_LocalShadowViews.push_back(first);
		}
	}

	void SceneRenderer::CountInstances(const DrawBatch& batch)
	{
		const GpuSubmesh& submesh = m_RenderScene.GetDrawItems()[batch.Item].Mesh->Submeshes[m_RenderScene.GetDrawItems()[batch.Item].Submesh];
		m_Stats.Batches++;
		m_Stats.Instances += batch.InstanceCount;
		m_Stats.Triangles += static_cast<uint64_t>(submesh.IndexCount / 3) * batch.InstanceCount;
	}

	void SceneRenderer::DrawInstances(const DrawBatch& batch)
	{
		Interop::DrawConstants constants = {};
		constants.FirstInstance = batch.FirstInstance;
		m_CommandList->setPushConstants(&constants, sizeof(constants));
		const DrawItem& item = m_RenderScene.GetDrawItems()[batch.Item];
		m_CommandList->drawIndexed(SubmeshArguments(item.Mesh->Submeshes[item.Submesh]).setInstanceCount(batch.InstanceCount));
		m_Stats.DrawCalls++;
		CountInstances(batch);
	}

	void SceneRenderer::DrawShadowInstances(const DrawBatch& batch, Interop::ShadowDrawConstants& constants)
	{
		constants.FirstInstance = batch.FirstInstance;
		m_CommandList->setPushConstants(&constants, sizeof(constants));
		const DrawItem& item = m_RenderScene.GetDrawItems()[batch.Item];
		m_CommandList->drawIndexed(SubmeshArguments(item.Mesh->Submeshes[item.Submesh]).setInstanceCount(batch.InstanceCount));
		m_Stats.ShadowDrawCalls++;
		CountInstances(batch);
	}

	// --- Shadows ---------------------------------------------------------------------------------------

	void SceneRenderer::ShadowPass()
	{
		if (!m_Specification.Settings.Shadows || m_RenderScene.GetShadowCasters().empty())
			return;
		static const RenderPassId s_Pass("Shadows", ProfileCategory::Shadows);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		nvrhi::IDevice* device = m_Context->GetNvrhiDevice();

		if (m_HasCascades)
		{
			nvrhi::ITexture* cascades = m_Context->GetCascadeShadowMap();
			const float resolution = static_cast<float>(cascades->getDesc().width);
			static const std::array<RenderPassId, ShadowMath::CascadeCount> s_CascadePasses = { RenderPassId("Cascade 0", ProfileCategory::Shadows), RenderPassId("Cascade 1", ProfileCategory::Shadows),
				RenderPassId("Cascade 2", ProfileCategory::Shadows), RenderPassId("Cascade 3", ProfileCategory::Shadows) };
			for (uint32_t cascade = 0; cascade < ShadowMath::CascadeCount; cascade++)
			{
				const RenderPassScope cascadeScope(m_CommandList, s_CascadePasses[cascade], GetGpuProfiler());
				if (!m_CascadeFramebuffers[cascade])
					m_CascadeFramebuffers[cascade] = device->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(nvrhi::FramebufferAttachment().setTexture(cascades).setArraySlice(cascade)));
				m_CommandList->clearDepthStencilTexture(cascades, nvrhi::TextureSubresourceSet(0, 1, cascade, 1), true, 0.0f, false, 0);
				DrawShadowCasters(m_CascadeFramebuffers[cascade], nvrhi::Viewport(resolution, resolution), m_Cascades.Cascades[cascade].ViewProjection, false, m_CascadeShadowViews[cascade]);
			}
		}

		const std::span<const LocalShadow> localShadows = m_RenderScene.GetLocalShadows();
		const std::span<const Interop::ShadowData> shadowData = m_RenderScene.GetShadowData();
		const bool anySpot = std::any_of(localShadows.begin(), localShadows.end(), [](const LocalShadow& shadow) { return shadow.Type == LightType::Spot; });
		if (anySpot)
		{
			nvrhi::ITexture* atlas = m_Context->GetSpotShadowAtlas();
			if (!m_SpotFramebuffer)
				m_SpotFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(atlas));
			m_CommandList->clearDepthStencilTexture(atlas, nvrhi::AllSubresources, true, 0.0f, false, 0);
			const float tile = static_cast<float>(atlas->getDesc().width / RendererContext::SpotAtlasTilesPerRow);
			for (size_t index = 0; index < localShadows.size(); index++)
			{
				const LocalShadow& shadow = localShadows[index];
				if (shadow.Type != LightType::Spot)
					continue;
				static const RenderPassId s_SpotPass("Spot Shadow", ProfileCategory::Shadows);
				const RenderPassScope spotScope(m_CommandList, s_SpotPass, GetGpuProfiler());
				const float x = static_cast<float>(shadow.Slot % RendererContext::SpotAtlasTilesPerRow) * tile;
				const float y = static_cast<float>(shadow.Slot / RendererContext::SpotAtlasTilesPerRow) * tile;
				DrawShadowCasters(m_SpotFramebuffer, nvrhi::Viewport(x, x + tile, y, y + tile, 0.0f, 1.0f), shadowData[shadow.ShadowIndex].ViewProjection, false, m_LocalShadowViews[index]);
			}
		}

		nvrhi::ITexture* cubes = m_Context->GetPointShadowCubes();
		const float pointResolution = static_cast<float>(cubes->getDesc().width);
		m_PointFramebuffers.resize(cubes->getDesc().arraySize);
		for (size_t index = 0; index < localShadows.size(); index++)
		{
			const LocalShadow& shadow = localShadows[index];
			if (shadow.Type != LightType::Point)
				continue;
			for (uint32_t face = 0; face < 6; face++)
			{
				const uint32_t slice = shadow.Slot * 6 + face;
				if (slice >= m_PointFramebuffers.size())
					break;
				static const RenderPassId s_PointPass("Point Shadow Face", ProfileCategory::Shadows);
				const RenderPassScope pointScope(m_CommandList, s_PointPass, GetGpuProfiler());
				if (!m_PointFramebuffers[slice])
					m_PointFramebuffers[slice] = device->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(nvrhi::FramebufferAttachment().setTexture(cubes).setArraySlice(slice)));
				m_CommandList->clearDepthStencilTexture(cubes, nvrhi::TextureSubresourceSet(0, 1, slice, 1), true, 0.0f, false, 0);
				// Cube faces are mirrored views (they match cube lookups): flipped winding. PrepareShadowViews
				// built the six faces' views one after another.
				const uint32_t view = m_LocalShadowViews[index] == NoShadowView ? NoShadowView : m_LocalShadowViews[index] + face;
				DrawShadowCasters(m_PointFramebuffers[slice], nvrhi::Viewport(pointResolution, pointResolution), ShadowMath::MakePointShadowFaceMatrix(shadow.Position, face, shadow.Range), true, view);
			}
		}
	}

	void SceneRenderer::DrawShadowCasters(nvrhi::IFramebuffer* framebuffer, const nvrhi::Viewport& viewport, const glm::mat4& viewProjection, bool mirrored, uint32_t view)
	{
		if (!framebuffer || view == NoShadowView)
			return;
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		PipelineCache& pipelines = m_Context->GetPipelines();
		const Pipelines& p = *m_Pipelines;
		Interop::ShadowDrawConstants constants = {};
		constants.ShadowViewProjection = viewProjection;

		for (const DrawBatch& batch : m_Instances.GetShadowBatches(view))
		{
			const DrawItem& item = items[batch.Item];
			// Blended materials cast shadows where their alpha passes the cutoff, like masked ones. Masked draws
			// evaluate the surface, which reads the frame constants (time) and the material.
			const bool masked = item.Material->AlphaMode != MaterialAlphaMode::Opaque;
			PipelineKey key;
			key.VertexShader = masked ? p.ShadowMaskedVS : p.ShadowVS;
			const bool unlit = item.Material->ShadingModel == MaterialShadingModel::Unlit;
			key.PixelShader = masked ? (item.Material->Surface ? item.Material->Surface->Get(unlit ? SurfaceProgram::ShadowMaskUnlit : SurfaceProgram::ShadowMask) : p.ShadowMaskedPS.Get()) : nullptr;
			key.InputLayout = m_Context->GetInputLayout(masked ? VertexLayout::Full : VertexLayout::PositionOnly);
			if (masked)
				key.BindingLayouts = { m_Context->GetFrameLayout(), m_Context->GetShadowLayout(), m_Context->GetMaterialLayout() };
			else
				key.BindingLayouts = { m_Context->GetShadowLayout(), nullptr, nullptr };
			key.Cull = CullModeFor(*item.Material);
			key.FrontCounterClockwise = mirrored == item.FrontFaceMirrored;
			key.Depth = DepthMode::TestWrite;
			key.DepthFormat = DepthFormat;
			nvrhi::IGraphicsPipeline* pipeline = pipelines.Get(key);
			if (!pipeline)
				continue;

			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(framebuffer);
			state.viewport.addViewportAndScissorRect(viewport);
			SetMeshBuffers(state, *item.Mesh, !masked);
			if (masked)
				state.addBindingSet(m_FrameSet).addBindingSet(m_ShadowSet).addBindingSet(item.Material->BindingSet);
			else
				state.addBindingSet(m_ShadowSet);
			m_CommandList->setGraphicsState(state);
			DrawShadowInstances(batch, constants);
		}
	}

	// --- Depth/normal prepass --------------------------------------------------------------------------

	void SceneRenderer::PrepassPass()
	{
		static const RenderPassId s_Pass("Depth Prepass", ProfileCategory::Rendering);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		m_CommandList->clearDepthStencilTexture(t.Depth, nvrhi::AllSubresources, true, 0.0f, false, 0);
		m_CommandList->clearTextureFloat(t.Normals, nvrhi::AllSubresources, nvrhi::Color(0.0f));
		if (t.EntityID)
			m_CommandList->clearTextureUInt(t.EntityID, nvrhi::AllSubresources, 0);

		const Pipelines& p = *m_Pipelines;
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		const bool pick = t.EntityID != nullptr;
		const nvrhi::Viewport viewport = GetFramebufferViewport(t.PrepassFramebuffer);
		for (const DrawBatch& batch : m_Instances.GetDepthBatches())
		{
			const DrawItem& item = items[batch.Item];
			const bool masked = item.Material->AlphaMode == MaterialAlphaMode::Mask;
			PipelineKey key;
			key.VertexShader = p.PrepassVS[masked ? 1 : 0];
			key.PixelShader = p.PrepassPS[(masked ? 1 : 0) + (pick ? 2 : 0)];
			if (masked && item.Material->Surface)
			{
				const bool unlit = item.Material->ShadingModel == MaterialShadingModel::Unlit;
				const SurfaceProgram lit = pick ? SurfaceProgram::PrepassMaskPick : SurfaceProgram::PrepassMask;
				const SurfaceProgram flat = pick ? SurfaceProgram::PrepassMaskPickUnlit : SurfaceProgram::PrepassMaskUnlit;
				key.PixelShader = item.Material->Surface->Get(unlit ? flat : lit);
			}
			key.InputLayout = m_Context->GetInputLayout(masked ? VertexLayout::Full : VertexLayout::PositionNormal);
			// Masked draws evaluate the surface, which reads the frame constants (time) and the material.
			if (masked)
				key.BindingLayouts = { m_Context->GetFrameLayout(), m_Context->GetViewLiteLayout(), m_Context->GetMaterialLayout() };
			else
				key.BindingLayouts = { m_Context->GetViewLiteLayout(), nullptr, nullptr };
			key.Cull = CullModeFor(*item.Material);
			key.FrontCounterClockwise = !item.FrontFaceMirrored;
			key.Depth = DepthMode::TestWrite;
			key.ColorFormats = { NormalFormat, pick ? EntityIDFormat : nvrhi::Format::UNKNOWN };
			key.DepthFormat = DepthFormat;
			nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
			if (!pipeline)
				continue;

			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(t.PrepassFramebuffer);
			if (masked)
				state.addBindingSet(m_FrameSet).addBindingSet(m_ViewLiteSet).addBindingSet(item.Material->BindingSet);
			else
				state.addBindingSet(m_ViewLiteSet);
			state.viewport.addViewportAndScissorRect(viewport);
			SetMeshBuffers(state, *item.Mesh, false);
			m_CommandList->setGraphicsState(state);
			DrawInstances(batch);
		}
	}

	void SceneRenderer::OverridePickPass()
	{
		const Targets& t = *m_Targets;
		const std::span<const DrawBatch> batches = m_Instances.GetOverridePickBatches();
		if (!t.EntityIDDepthFramebuffer || batches.empty())
			return;
		static const RenderPassId s_Pass("Override Picking", ProfileCategory::Editor);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Pipelines& p = *m_Pipelines;
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		const nvrhi::Viewport viewport = GetFramebufferViewport(t.EntityIDDepthFramebuffer);
		for (const DrawBatch& batch : batches)
		{
			const DrawItem& item = items[batch.Item];
			PipelineKey key;
			key.VertexShader = p.OverlayPickVS;
			key.PixelShader = p.OverlayPickPS;
			key.InputLayout = m_Context->GetInputLayout(VertexLayout::PositionOnly);
			key.BindingLayouts[0] = p.OverlayMeshLayout;
			// The faces the override shows and the renderer's own: a preview that hides faces (a one-sided material
			// on a two-sided card seen from behind) keeps them as the target, so a drop does what the label said.
			// Faces neither shows stay culled.
			const bool doubleSided = item.Material->DoubleSided || (item.OwnMaterial && item.OwnMaterial->DoubleSided);
			key.Cull = doubleSided ? nvrhi::RasterCullMode::None : nvrhi::RasterCullMode::Back;
			key.FrontCounterClockwise = !item.FrontFaceMirrored;
			// Against the prepass depth, without writing it: what is in front keeps its pixels, and the transform
			// matches the prepass bit for bit, so an opaque override's own surface passes.
			key.Depth = DepthMode::TestOnly;
			key.ColorFormats[0] = EntityIDFormat;
			key.DepthFormat = DepthFormat;
			nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
			if (!pipeline)
				continue;
			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(t.EntityIDDepthFramebuffer).addBindingSet(m_OverlayViewSet);
			state.addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(item.Mesh->Positions).setSlot(0));
			state.setIndexBuffer(nvrhi::IndexBufferBinding().setBuffer(item.Mesh->Indices).setFormat(item.Mesh->IndexFormat));
			state.viewport.addViewportAndScissorRect(viewport);
			m_CommandList->setGraphicsState(state);
			Interop::OverlayDrawConstants constants = {};
			DrawOverlayInstances(batch, constants);
		}
	}

	void SceneRenderer::IconPickPass(const SceneRendererOptions& options)
	{
		const Targets& t = *m_Targets;
		if (!options.Icons || !t.EntityIDFramebuffer || m_RenderScene.GetIconItems().empty())
			return;
		static const RenderPassId s_Pass("Icon Picking", ProfileCategory::Editor);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Pipelines& p = *m_Pipelines;
		PipelineKey key;
		key.VertexShader = p.IconVS;
		key.PixelShader = p.IconPickPS;
		key.BindingLayouts[0] = p.IconLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.ColorFormats[0] = EntityIDFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
		if (!pipeline)
			return;
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(t.EntityIDFramebuffer).addBindingSet(m_IconViewSet);
		state.viewport.addViewportAndScissorRect(GetFramebufferViewport(t.EntityIDFramebuffer));
		m_CommandList->setGraphicsState(state);
		for (const IconItem& icon : m_RenderScene.GetIconItems())
		{
			Interop::IconDrawConstants constants = {};
			constants.Position = icon.Position;
			constants.Size = 16.0f * std::max(options.ContentScale, 0.25f);
			constants.Color = icon.Color;
			constants.Icon = static_cast<uint32_t>(icon.Icon);
			constants.PickID = icon.PickID;
			m_CommandList->setPushConstants(&constants, sizeof(constants));
			m_CommandList->draw(nvrhi::DrawArguments().setVertexCount(6));
		}
	}

	// --- Forward ---------------------------------------------------------------------------------------

	void SceneRenderer::ForwardPass()
	{
		static const RenderPassId s_Pass("Opaque", ProfileCategory::Rendering);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const RenderCamera& camera = m_Camera;
		if (camera.ClearMode == CameraClearMode::SolidColor)
		{
			const glm::vec3 background = LinearColor(camera.BackgroundColor);
			m_CommandList->clearTextureFloat(t.HDR, nvrhi::AllSubresources, nvrhi::Color(background.r, background.g, background.b, 1.0f));
		}
		else
		{
			m_CommandList->clearTextureFloat(t.HDR, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		}

		const Pipelines& p = *m_Pipelines;
		const uint32_t burley = m_Specification.Settings.Diffuse == DiffuseModel::Burley ? 3 : 0;
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		const nvrhi::Viewport viewport = GetFramebufferViewport(t.ForwardFramebuffer);
		for (const DrawBatch& batch : m_Instances.GetForwardBatches())
		{
			const DrawItem& item = items[batch.Item];
			const bool masked = item.Material->AlphaMode == MaterialAlphaMode::Mask;
			PipelineKey key;
			key.VertexShader = p.ForwardVS;
			key.PixelShader = ForwardPixelShader(p.ForwardPS, *item.Material, masked ? 1 : 0, burley);
			key.InputLayout = m_Context->GetInputLayout(VertexLayout::Full);
			key.BindingLayouts = { m_Context->GetFrameLayout(), m_Context->GetViewLayout(), m_Context->GetMaterialLayout() };
			key.Cull = CullModeFor(*item.Material);
			key.FrontCounterClockwise = !item.FrontFaceMirrored;
			key.Depth = DepthMode::TestOnly;
			key.ColorFormats[0] = HDRFormat;
			key.DepthFormat = DepthFormat;
			nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
			if (!pipeline)
				continue;

			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(t.ForwardFramebuffer).addBindingSet(m_FrameSet).addBindingSet(m_ViewSet).addBindingSet(item.Material->BindingSet);
			state.viewport.addViewportAndScissorRect(viewport);
			SetMeshBuffers(state, *item.Mesh, false);
			m_CommandList->setGraphicsState(state);
			DrawInstances(batch);
		}
	}

	void SceneRenderer::SkyboxPass()
	{
		if (!m_SkyboxVisible)
			return;
		static const RenderPassId s_Pass("Skybox", ProfileCategory::Rendering);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineKey key;
		key.VertexShader = p.SkyboxVS;
		key.PixelShader = p.SkyboxPS;
		key.BindingLayouts = { m_Context->GetFrameLayout(), m_Context->GetViewLayout(), nullptr };
		key.Cull = nvrhi::RasterCullMode::None;
		key.Depth = DepthMode::TestOnly;
		key.ColorFormats[0] = HDRFormat;
		key.DepthFormat = DepthFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
		if (!pipeline)
			return;
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(t.ForwardFramebuffer).addBindingSet(m_FrameSet).addBindingSet(m_ViewSet);
		state.viewport.addViewportAndScissorRect(GetFramebufferViewport(t.ForwardFramebuffer));
		m_CommandList->setGraphicsState(state);
		// The view set carries push constants (DrawConstants); unused here but declared by the layout.
		const Interop::DrawConstants unused = {};
		m_CommandList->setPushConstants(&unused, sizeof(unused));
		m_CommandList->draw(nvrhi::DrawArguments().setVertexCount(3));
	}

	void SceneRenderer::TransparentPass()
	{
		const std::span<const DrawBatch> transparent = m_Instances.GetTransparentBatches();
		const std::span<const ParticleBatch> particles = m_Particles ? m_Particles->GetBatches() : std::span<const ParticleBatch>();
		const bool worldText = std::any_of(m_TextDraws.begin(), m_TextDraws.end(), [](const TextDraw& draw) { return draw.WorldSpace; });
		if (transparent.empty() && particles.empty() && !worldText)
			return;
		static const RenderPassId s_Pass("Transparent", ProfileCategory::Rendering);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const uint32_t burley = m_Specification.Settings.Diffuse == DiffuseModel::Burley ? 3 : 0;
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		const nvrhi::Viewport viewport = GetFramebufferViewport(t.ForwardFramebuffer);
		// Both lists are back to front: merge them by view depth (a fire behind a window draws first). A mesh
		// batch never spans a particle batch (InstanceBatcher::BuildTransparent), so its first item decides.
		auto particleFirst = [&](size_t mesh, size_t particle) {
			return particle < particles.size() && (mesh == transparent.size() || particles[particle].ViewDepth > items[transparent[mesh].Item].ViewDepth);
		};
		// Consecutive particle batches are one "Particles" pass. On the GPU only while there are a few runs:
		// every timer query costs a pass from a fixed pool and breaks the render pass, and many particle
		// systems interleaved with glass would use them up (their GPU time is then the Transparent pass's).
		constexpr size_t MaxTimedParticleRuns = 4;
		size_t runs = 0;
		if (GetGpuProfiler())
		{
			bool inRun = false;
			for (size_t mesh = 0, particle = 0; mesh < transparent.size() || particle < particles.size();)
			{
				const bool first = particleFirst(mesh, particle);
				runs += first && !inRun ? 1 : 0;
				inRun = first;
				if (first)
					particle++;
				else
					mesh++;
			}
		}
		GpuProfiler* particleTimer = runs <= MaxTimedParticleRuns ? GetGpuProfiler() : nullptr;
		static const RenderPassId s_ParticlesPass("Particles", ProfileCategory::Particles);
		std::optional<RenderPassScope> particleRun;
		size_t mesh = 0;
		size_t particle = 0;
		while (mesh < transparent.size() || particle < particles.size())
		{
			if (particleFirst(mesh, particle))
			{
				if (!particleRun)
					particleRun.emplace(m_CommandList, s_ParticlesPass, particleTimer);
				m_Particles->Render(m_CommandList, t.ForwardFramebuffer, static_cast<uint32_t>(particle++));
			}
			else
			{
				particleRun.reset();
				DrawTransparentBatch(transparent[mesh++], burley, viewport);
			}
		}
		particleRun.reset();
		if (worldText)
			TextPass(true);
	}

	void SceneRenderer::DrawTransparentBatch(const DrawBatch& batch, uint32_t burley, const nvrhi::Viewport& viewport)
	{
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		const DrawItem& item = m_RenderScene.GetDrawItems()[batch.Item];
		// Double-sided surfaces draw their back faces first, so their front faces composite on top.
		const nvrhi::RasterCullMode passes[2] = { nvrhi::RasterCullMode::Front, nvrhi::RasterCullMode::Back };
		const uint32_t passCount = item.Material->DoubleSided ? 2 : 1;
		for (uint32_t pass = 0; pass < passCount; pass++)
		{
			PipelineKey key;
			key.VertexShader = p.ForwardVS;
			key.PixelShader = ForwardPixelShader(p.ForwardPS, *item.Material, 2, burley);
			key.InputLayout = m_Context->GetInputLayout(VertexLayout::Full);
			key.BindingLayouts = { m_Context->GetFrameLayout(), m_Context->GetViewLayout(), m_Context->GetMaterialLayout() };
			key.Cull = item.Material->DoubleSided ? passes[pass] : nvrhi::RasterCullMode::Back;
			key.FrontCounterClockwise = !item.FrontFaceMirrored;
			key.Depth = DepthMode::TestOnly;
			key.Blend[0] = BlendPreset::AlphaBlend;
			key.ColorFormats[0] = HDRFormat;
			key.DepthFormat = DepthFormat;
			nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
			if (!pipeline)
				continue;
			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(t.ForwardFramebuffer).addBindingSet(m_FrameSet).addBindingSet(m_ViewSet).addBindingSet(item.Material->BindingSet);
			state.viewport.addViewportAndScissorRect(viewport);
			SetMeshBuffers(state, *item.Mesh, false);
			m_CommandList->setGraphicsState(state);
			DrawInstances(batch);
		}
	}

}
