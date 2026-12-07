#include "mppch.h"
#include "SceneRenderer.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/RendererContext.h"
#include "Melaphyre/Renderer/SceneRendererInternal.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include "ShaderInterop/PassConstants.h"

#include <glm/gtc/constants.hpp>

// Text, debug lines and editor overlays of SceneRenderer (Docs/Design/SceneRenderer.md §16).

namespace Melaphyre {

	namespace {

		constexpr glm::vec4 SelectionColor = glm::vec4(1.0f, 0.55f, 0.1f, 1.0f);
		constexpr glm::vec4 SelectionChildColor = glm::vec4(1.0f, 0.78f, 0.5f, 1.0f);
		constexpr glm::vec4 WireframeColor = glm::vec4(0.08f, 0.08f, 0.08f, 0.75f);
		constexpr glm::vec4 CameraFrustumColor = glm::vec4(0.85f, 0.85f, 0.85f, 1.0f);
		constexpr glm::vec4 LightGizmoColor = glm::vec4(1.0f, 0.9f, 0.4f, 1.0f);
		constexpr float LineAntiAlias = 1.0f;

		template<int Length>
		bool IsFinite(const glm::vec<Length, float>& value)
		{
			for (int i = 0; i < Length; i++)
			{
				if (!std::isfinite(value[i]))
					return false;
			}
			return true;
		}

		bool IsDescendantOfSelection(const entt::registry& registry, Scene& scene, entt::entity entity, const std::unordered_set<UUID>& selection)
		{
			const RelationshipComponent* relationship = registry.try_get<RelationshipComponent>(entity);
			for (size_t depth = 0; relationship && static_cast<uint64_t>(relationship->Parent) != 0 && depth < 256; depth++)
			{
				if (selection.contains(relationship->Parent))
					return true;
				const Entity parent = scene.GetEntityByUUID(relationship->Parent);
				relationship = parent ? registry.try_get<RelationshipComponent>(parent.GetHandle()) : nullptr;
			}
			return false;
		}

	}

	bool SceneRenderer::CompareTextDraws(const TextDraw& a, const TextDraw& b)
	{
		if (a.WorldSpace != b.WorldSpace)
			return !a.WorldSpace;
		if (a.WorldSpace && a.ViewDepth != b.ViewDepth)
			return a.ViewDepth > b.ViewDepth;
		// Glyph ranges follow the hierarchy order: a deterministic tie-break.
		return a.FirstGlyph < b.FirstGlyph;
	}

	void SceneRenderer::PrepareText(Scene& scene, const SceneRendererOptions& options)
	{
		m_Glyphs.clear();
		m_TextDraws.clear();
		RenderResourceCache& resources = m_Context->GetResources();
		entt::registry& registry = scene.GetRegistry();
		const float contentScale = std::isfinite(options.ContentScale) ? std::clamp(options.ContentScale, 0.25f, 8.0f) : 1.0f;
		const glm::vec2 viewport(static_cast<float>(m_Specification.Width), static_cast<float>(m_Specification.Height));

		for (const TextItem& item : m_RenderScene.GetTextItems())
		{
			const TextRendererComponent* text = registry.try_get<TextRendererComponent>(item.Entity);
			if (!text)
				continue;
			const bool worldSpace = text->Space == TextSpace::World;
			if (!worldSpace && !options.ScreenText)
				continue;
			const GpuFont* font = resources.GetFont(text->Font);
			if (!font)
				continue;

			const float fontSize = std::isfinite(text->FontSize) ? std::clamp(text->FontSize, 0.0f, 4096.0f) : 32.0f;
			const float size = worldSpace ? fontSize / 100.0f : fontSize * contentScale;
			CachedText& cached = m_TextCache[item.Entity];
			if (cached.Text != text->Text || cached.Font != font->Source->GetHandle() || cached.FontVersion != font->Version || cached.Size != size || cached.Alignment != text->Alignment)
			{
				cached.Text = text->Text;
				cached.Font = font->Source->GetHandle();
				cached.FontVersion = font->Version;
				cached.Size = size;
				cached.Alignment = text->Alignment;
				TextLayoutSettings settings;
				settings.Size = size;
				settings.Alignment = text->Alignment;
				settings.SnapToPixels = !worldSpace;
				TextLayout::Layout(*font->Source, text->Text, settings, cached.Block);
			}
			cached.LastUsedFrame = m_FrameIndex;
			if (cached.Block.Glyphs.empty())
				continue;

			glm::vec2 origin;
			if (worldSpace)
			{
				origin = TextLayout::GetAnchorOffset(text->Anchor, glm::vec2(0.0f), cached.Block.Size);
			}
			else
			{
				const glm::vec2 offset = IsFinite(text->Offset) ? text->Offset * contentScale : glm::vec2(0.0f);
				origin = glm::round(TextLayout::GetAnchorOffset(text->Anchor, viewport, cached.Block.Size) + offset);
			}

			TextDraw draw;
			draw.Font = font;
			draw.FirstGlyph = static_cast<uint32_t>(m_Glyphs.size());
			draw.GlyphCount = static_cast<uint32_t>(cached.Block.Glyphs.size());
			draw.World = item.World;
			draw.WorldSpace = worldSpace;
			draw.ViewDepth = item.ViewDepth;
			const uint32_t color = PackColorRGBA8(text->Color);
			for (const LaidOutGlyph& glyph : cached.Block.Glyphs)
			{
				Interop::TextGlyph gpuGlyph = {};
				gpuGlyph.Rect = glyph.Rect + glm::vec4(origin, origin);
				gpuGlyph.UVRect = glyph.UVRect;
				gpuGlyph.Color = color;
				m_Glyphs.push_back(gpuGlyph);
			}
			m_TextDraws.push_back(draw);
		}

		// Screen-space text keeps the hierarchy order; world-space text composites back to front.
		std::sort(m_TextDraws.begin(), m_TextDraws.end(), CompareTextDraws);
		// Forget layouts of entities that no longer show text, and binding sets of fonts no longer used.
		std::erase_if(m_TextCache, [this](const auto& entry) { return entry.second.LastUsedFrame + 120 < m_FrameIndex; });
		std::erase_if(m_TextSets, [this](const auto& entry) { return entry.second.LastUsedFrame + 120 < m_FrameIndex; });
		m_Stats.TextGlyphs = static_cast<uint32_t>(m_Glyphs.size());

		if (!m_Glyphs.empty())
		{
			const nvrhi::IBuffer* previous = m_GlyphBuffer;
			if (!EnsureBufferCapacity(m_GlyphBuffer, m_GlyphCapacity, static_cast<uint32_t>(m_Glyphs.size()), sizeof(Interop::TextGlyph), "Text Glyphs"))
			{
				m_Glyphs.clear();
				m_TextDraws.clear();
			}
			else if (m_GlyphBuffer.Get() != previous)
			{
				m_TextSets.clear();
			}
		}
	}

	void SceneRenderer::PrepareLines(Scene& scene, const SceneRendererOptions& options)
	{
		m_FrameLines.Clear();
		if (options.DebugLines)
		{
			m_FrameLines.Append(DebugDraw::GetLines());
			m_FrameLines.Append(m_DebugDrawList.GetLines());
			if (const SceneLineProvider& provider = Renderer::GetScriptLineProvider())
				provider(scene, m_FrameLines);
		}
		if (options.Colliders)
		{
			if (const SceneLineProvider& provider = Renderer::GetColliderLineProvider())
				provider(scene, m_FrameLines);
		}
		if (options.Navigation)
		{
			if (const SceneLineProvider& provider = Renderer::GetNavigationLineProvider())
				provider(scene, m_FrameLines);
		}

		entt::registry& registry = scene.GetRegistry();
		if (options.CameraFrustums)
		{
			const float aspect = static_cast<float>(m_Specification.Width) / static_cast<float>(std::max(m_Specification.Height, 1u));
			for (const CameraItem& item : m_RenderScene.GetCameraItems())
			{
				const CameraComponent* component = registry.try_get<CameraComponent>(item.Entity);
				if (!component)
					continue;
				const RenderCamera camera = RenderCamera::FromComponent(*component, item.World, aspect);
				m_FrameLines.AddFrustum(glm::inverse(camera.GetCullingProjection() * camera.View), CameraFrustumColor);
			}
		}
		if (options.LightGizmos)
		{
			for (const IconItem& icon : m_RenderScene.GetIconItems())
			{
				const LightComponent* light = icon.Icon == EditorIcon::Light ? registry.try_get<LightComponent>(icon.Entity) : nullptr;
				const WorldTransformComponent* transform = light ? registry.try_get<WorldTransformComponent>(icon.Entity) : nullptr;
				if (!transform)
					continue;
				const Interop::LightData data = PackLight(*light, transform->Matrix);
				if (light->Type == LightType::Point)
					m_FrameLines.AddSphere(data.Position, data.Range, LightGizmoColor);
				else if (light->Type == LightType::Spot)
					m_FrameLines.AddCone(data.Position, data.Direction, data.Range, glm::radians(std::clamp(light->OuterConeAngle, 0.2f, 89.0f)), LightGizmoColor);
				else
					m_FrameLines.AddRay(data.Position, data.Direction * 2.0f, LightGizmoColor);
			}
		}

		// Depth-tested lines first, then the ones drawn on top.
		m_LineSegments.clear();
		const float contentScale = std::isfinite(options.ContentScale) ? std::clamp(options.ContentScale, 0.25f, 8.0f) : 1.0f;
		for (int pass = 0; pass < 2; pass++)
		{
			for (const DebugLine& line : m_FrameLines.GetLines())
			{
				if (line.DepthTest != (pass == 0))
					continue;
				if (!IsFinite(line.Start) || !IsFinite(line.End))
					continue;
				Interop::LineSegment segment = {};
				segment.Start = line.Start;
				segment.End = line.End;
				segment.Color = PackColorRGBA8(line.Color);
				segment.Width = (std::isfinite(line.Width) ? std::clamp(line.Width, 0.5f, 64.0f) : 1.5f) * contentScale;
				m_LineSegments.push_back(segment);
			}
			if (pass == 0)
				m_DepthTestedLineCount = static_cast<uint32_t>(m_LineSegments.size());
		}
		m_Stats.DebugLines = static_cast<uint32_t>(m_LineSegments.size());
		if (m_LineSegments.empty())
			return;

		const nvrhi::IBuffer* previous = m_LineBuffer;
		if (!EnsureBufferCapacity(m_LineBuffer, m_LineCapacity, static_cast<uint32_t>(m_LineSegments.size()), sizeof(Interop::LineSegment), "Debug Lines"))
		{
			m_LineSegments.clear();
			return;
		}
		if (m_LineBuffer.Get() != previous || !m_LineSet)
		{
			RunGpuWork(m_Context->GetDevice(), "SceneRenderer::PrepareLines", [&]() {
				m_LineSet = m_Context->GetNvrhiDevice()->createBindingSet(nvrhi::BindingSetDesc()
																			  .addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_ViewBuffer))
																			  .addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, m_LineBuffer))
																			  .addItem(nvrhi::BindingSetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::LineDrawConstants))),
					m_Pipelines->LineLayout);
			});
			if (!m_LineSet)
				m_LineSegments.clear();
		}
	}

	void SceneRenderer::OverlayPass(const SceneRendererOptions& options)
	{
		static const RenderPassId s_Pass("Overlays", ProfileCategory::Rendering);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		SelectionPass(options);
		if (options.Grid)
			GridPass(options);
		if (options.Wireframe)
			WireframePass();
		if (!m_LineSegments.empty())
			LinePass();
		if (options.Icons && !m_RenderScene.GetIconItems().empty())
			IconPass(options);
		const bool screenText = std::any_of(m_TextDraws.begin(), m_TextDraws.end(), [](const TextDraw& draw) { return !draw.WorldSpace; });
		if (screenText)
			TextPass(false);
		// Canvases over everything (screen), or in the world with the depth test (the Scene view).
		if (m_Renderer2D && m_Renderer2D->HasUI())
			m_Renderer2D->RenderUI(m_CommandList, options.UI == UIRenderMode::World ? m_Targets->OutputDepthFramebuffer.Get() : m_Targets->OutputFramebuffer.Get());
	}

	void SceneRenderer::PrepareOutline(Scene& scene, const SceneRendererOptions& options)
	{
		m_OutlineSelected.clear();
		m_OutlineChildren.clear();
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		if (options.SelectionOutline && !options.Selection.empty() && m_Targets->MaskFramebuffer)
		{
			m_SelectionSet.clear();
			m_SelectionSet.insert(options.Selection.begin(), options.Selection.end());
			entt::registry& registry = scene.GetRegistry();
			for (uint32_t index = 0; index < items.size(); index++)
			{
				const DrawItem& item = items[index];
				if (!item.Visible || !registry.valid(item.Entity))
					continue;
				if (m_SelectionSet.contains(registry.get<IDComponent>(item.Entity).ID))
					m_OutlineSelected.push_back(index);
				else if (IsDescendantOfSelection(registry, scene, item.Entity, m_SelectionSet))
					m_OutlineChildren.push_back(index);
			}
		}
		m_Instances.BuildOutline(items, m_OutlineSelected, m_OutlineChildren);
	}

	void SceneRenderer::DrawOverlayInstances(const DrawBatch& batch, Interop::OverlayDrawConstants& constants)
	{
		constants.FirstInstance = batch.FirstInstance;
		m_CommandList->setPushConstants(&constants, sizeof(constants));
		const DrawItem& item = m_RenderScene.GetDrawItems()[batch.Item];
		const GpuSubmesh& submesh = item.Mesh->Submeshes[item.Submesh];
		m_CommandList->drawIndexed(nvrhi::DrawArguments().setVertexCount(submesh.IndexCount).setStartIndexLocation(submesh.IndexOffset).setStartVertexLocation(submesh.BaseVertex).setInstanceCount(batch.InstanceCount));
		m_Stats.DrawCalls++;
		CountInstances(batch);
	}

	void SceneRenderer::SelectionPass(const SceneRendererOptions& options)
	{
		const Targets& t = *m_Targets;
		const std::span<const DrawBatch> selected = m_Instances.GetSelectedBatches();
		const std::span<const DrawBatch> children = m_Instances.GetChildBatches();
		if (!t.MaskFramebuffer || (selected.empty() && children.empty()))
			return;
		static const RenderPassId s_Pass("Selection Outline", ProfileCategory::Editor);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());

		const Pipelines& p = *m_Pipelines;
		PipelineCache& pipelines = m_Context->GetPipelines();
		m_CommandList->clearTextureFloat(t.SelectionMask, nvrhi::AllSubresources, nvrhi::Color(0.0f));
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		const nvrhi::Viewport viewport = GetFramebufferViewport(t.MaskFramebuffer);
		// Visible parts (depth-tested) and occluded parts; the mask keeps the maximum.
		for (int pass = 0; pass < 2; pass++)
		{
			PipelineKey key;
			key.VertexShader = p.OverlayMeshVS;
			key.PixelShader = p.SelectionMaskPS;
			key.InputLayout = m_Context->GetInputLayout(VertexLayout::PositionOnly);
			key.BindingLayouts[0] = p.OverlayMeshLayout;
			key.Cull = nvrhi::RasterCullMode::None;
			key.Depth = pass == 0 ? DepthMode::TestOnly : DepthMode::None;
			key.Blend[0] = BlendPreset::Max;
			key.ColorFormats[0] = MaskFormat;
			key.DepthFormat = DepthFormat;
			nvrhi::IGraphicsPipeline* pipeline = pipelines.Get(key);
			if (!pipeline)
				continue;
			for (int group = 0; group < 2; group++)
			{
				Interop::OverlayDrawConstants constants = {};
				// Selected entities 1, their descendants 0.7; occluded parts 0.4.
				constants.Color = glm::vec4(pass == 0 ? (group == 0 ? 1.0f : 0.7f) : 0.4f, 0.0f, 0.0f, 0.0f);
				for (const DrawBatch& batch : group == 0 ? selected : children)
				{
					const DrawItem& item = items[batch.Item];
					nvrhi::GraphicsState state;
					state.setPipeline(pipeline).setFramebuffer(t.MaskFramebuffer).addBindingSet(m_OverlayViewSet);
					state.viewport.addViewportAndScissorRect(viewport);
					state.addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(item.Mesh->Positions).setSlot(0).setOffset(0));
					state.setIndexBuffer(nvrhi::IndexBufferBinding().setBuffer(item.Mesh->Indices).setFormat(item.Mesh->IndexFormat).setOffset(0));
					m_CommandList->setGraphicsState(state);
					DrawOverlayInstances(batch, constants);
				}
			}
		}

		PipelineKey key;
		key.VertexShader = p.FullscreenVS;
		key.PixelShader = p.OutlinePS;
		key.BindingLayouts[0] = p.OutlineLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Blend[0] = BlendPreset::AlphaBlend;
		key.ColorFormats[0] = OutputFormat;
		Interop::OutlineConstants outline = {};
		outline.Color = SelectionColor;
		outline.ChildColor = SelectionChildColor;
		outline.Thickness = 2.0f * std::clamp(options.ContentScale, 0.25f, 8.0f);
		outline.OccludedAlpha = 0.4f;
		DrawFullscreenPass(m_CommandList, pipelines.Get(key), t.OutputFramebuffer, t.OutlineSet, &outline, sizeof(outline));
	}

	void SceneRenderer::GridPass(const SceneRendererOptions& options)
	{
		static const RenderPassId s_Pass("Grid", ProfileCategory::Editor);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineKey key;
		key.VertexShader = p.GridVS;
		key.PixelShader = p.GridPS;
		key.BindingLayouts[0] = p.GridLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Depth = DepthMode::TestOnly;
		key.Blend[0] = BlendPreset::AlphaBlend;
		key.ColorFormats[0] = OutputFormat;
		key.DepthFormat = DepthFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
		if (!pipeline)
			return;

		const glm::vec3 position = m_Camera.Position;
		const float halfSize = std::max(50.0f, 20.0f * std::abs(position.y));
		Interop::GridConstants grid = {};
		grid.Plane = glm::vec4(position.x, position.z, halfSize, halfSize);
		grid.MinorCell = 1.0f;
		grid.MajorCell = 10.0f;
		grid.LineWidth = std::clamp(options.ContentScale, 0.25f, 8.0f);
		grid.Opacity = 1.0f;
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(t.OutputDepthFramebuffer).addBindingSet(m_GridViewSet);
		state.viewport.addViewportAndScissorRect(GetFramebufferViewport(t.OutputDepthFramebuffer));
		m_CommandList->setGraphicsState(state);
		m_CommandList->setPushConstants(&grid, sizeof(grid));
		m_CommandList->draw(nvrhi::DrawArguments().setVertexCount(6));
	}

	void SceneRenderer::WireframePass()
	{
		if (!m_Context->GetDevice().GetInfo().FillModeNonSolid)
		{
			if (!m_WireframeWarned)
				MP_CORE_WARN("SceneRenderer '{}': the GPU cannot draw wireframes (fillModeNonSolid); the wireframe overlay is off", m_Specification.DebugName);
			m_WireframeWarned = true;
			return;
		}
		static const RenderPassId s_Pass("Wireframe", ProfileCategory::Editor);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineKey key;
		key.VertexShader = p.OverlayMeshVS;
		key.PixelShader = p.WireframePS;
		key.InputLayout = m_Context->GetInputLayout(VertexLayout::PositionOnly);
		key.BindingLayouts[0] = p.OverlayMeshLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Fill = nvrhi::RasterFillMode::Wireframe;
		key.Depth = DepthMode::TestOnly;
		key.Blend[0] = BlendPreset::AlphaBlend;
		key.ColorFormats[0] = OutputFormat;
		key.DepthFormat = DepthFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
		if (!pipeline)
			return;
		const nvrhi::Viewport viewport = GetFramebufferViewport(t.OutputDepthFramebuffer);
		const std::span<const DrawItem> items = m_RenderScene.GetDrawItems();
		Interop::OverlayDrawConstants constants = {};
		constants.Color = WireframeColor;
		// Every visible item is in one forward or transparent batch, which shares a mesh and submesh.
		for (const std::span<const DrawBatch> batches : { m_Instances.GetForwardBatches(), m_Instances.GetTransparentBatches() })
		{
			for (const DrawBatch& batch : batches)
			{
				const DrawItem& item = items[batch.Item];
				nvrhi::GraphicsState state;
				state.setPipeline(pipeline).setFramebuffer(t.OutputDepthFramebuffer).addBindingSet(m_OverlayViewSet);
				state.viewport.addViewportAndScissorRect(viewport);
				state.addVertexBuffer(nvrhi::VertexBufferBinding().setBuffer(item.Mesh->Positions).setSlot(0).setOffset(0));
				state.setIndexBuffer(nvrhi::IndexBufferBinding().setBuffer(item.Mesh->Indices).setFormat(item.Mesh->IndexFormat).setOffset(0));
				m_CommandList->setGraphicsState(state);
				DrawOverlayInstances(batch, constants);
			}
		}
	}

	void SceneRenderer::LinePass()
	{
		static const RenderPassId s_Pass("Debug Lines", ProfileCategory::Rendering);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		const uint32_t total = static_cast<uint32_t>(m_LineSegments.size());
		const uint32_t ranges[2][2] = { { 0, m_DepthTestedLineCount }, { m_DepthTestedLineCount, total - m_DepthTestedLineCount } };
		for (int pass = 0; pass < 2; pass++)
		{
			if (ranges[pass][1] == 0)
				continue;
			const bool depthTested = pass == 0;
			PipelineKey key;
			key.VertexShader = p.LinesVS;
			key.PixelShader = p.LinesPS;
			key.BindingLayouts[0] = p.LineLayout;
			key.Cull = nvrhi::RasterCullMode::None;
			key.Depth = depthTested ? DepthMode::TestOnly : DepthMode::None;
			key.Blend[0] = BlendPreset::AlphaBlend;
			key.ColorFormats[0] = OutputFormat;
			key.DepthFormat = depthTested ? DepthFormat : nvrhi::Format::UNKNOWN;
			nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
			if (!pipeline)
				continue;
			nvrhi::IFramebuffer* framebuffer = depthTested ? t.OutputDepthFramebuffer : t.OutputFramebuffer;
			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(m_LineSet);
			state.viewport.addViewportAndScissorRect(GetFramebufferViewport(framebuffer));
			m_CommandList->setGraphicsState(state);
			Interop::LineDrawConstants constants = {};
			constants.FirstSegment = ranges[pass][0];
			constants.AntiAlias = LineAntiAlias;
			m_CommandList->setPushConstants(&constants, sizeof(constants));
			m_CommandList->draw(nvrhi::DrawArguments().setVertexCount(6).setInstanceCount(ranges[pass][1]));
			m_Stats.DrawCalls++;
		}
	}

	void SceneRenderer::IconPass(const SceneRendererOptions& options)
	{
		static const RenderPassId s_Pass("Icons", ProfileCategory::Editor);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineKey key;
		key.VertexShader = p.IconVS;
		key.PixelShader = p.IconPS;
		key.BindingLayouts[0] = p.IconLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Blend[0] = BlendPreset::AlphaBlend;
		key.ColorFormats[0] = OutputFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
		if (!pipeline)
			return;
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(t.OutputFramebuffer).addBindingSet(m_IconViewSet);
		state.viewport.addViewportAndScissorRect(GetFramebufferViewport(t.OutputFramebuffer));
		m_CommandList->setGraphicsState(state);
		for (const IconItem& icon : m_RenderScene.GetIconItems())
		{
			Interop::IconDrawConstants constants = {};
			constants.Position = icon.Position;
			constants.Size = 16.0f * std::clamp(options.ContentScale, 0.25f, 8.0f);
			constants.Color = icon.Color;
			constants.Icon = static_cast<uint32_t>(icon.Icon);
			constants.PickID = icon.PickID;
			m_CommandList->setPushConstants(&constants, sizeof(constants));
			m_CommandList->draw(nvrhi::DrawArguments().setVertexCount(6));
			m_Stats.DrawCalls++;
		}
	}

	void SceneRenderer::TextPass(bool worldSpace)
	{
		static const RenderPassId s_WorldTextPass("World Text", ProfileCategory::UI);
		static const RenderPassId s_ScreenTextPass("Screen Text", ProfileCategory::UI);
		const RenderPassScope passScope(m_CommandList, worldSpace ? s_WorldTextPass : s_ScreenTextPass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineKey key;
		key.VertexShader = worldSpace ? p.TextWorldVS : p.TextVS;
		key.PixelShader = p.TextPS;
		key.BindingLayouts[0] = p.TextLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Depth = worldSpace ? DepthMode::TestOnly : DepthMode::None;
		key.Blend[0] = BlendPreset::AlphaBlend;
		key.ColorFormats[0] = worldSpace ? HDRFormat : OutputFormat;
		key.DepthFormat = worldSpace ? DepthFormat : nvrhi::Format::UNKNOWN;
		nvrhi::IGraphicsPipeline* pipeline = m_Context->GetPipelines().Get(key);
		if (!pipeline)
			return;
		nvrhi::IFramebuffer* framebuffer = worldSpace ? t.ForwardFramebuffer : t.OutputFramebuffer;
		const nvrhi::Viewport viewport = GetFramebufferViewport(framebuffer);
		for (const TextDraw& draw : m_TextDraws)
		{
			if (draw.WorldSpace != worldSpace)
				continue;
			nvrhi::IBindingSet* bindings = GetTextBindingSet(*draw.Font);
			if (!bindings)
				continue;
			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(bindings);
			state.viewport.addViewportAndScissorRect(viewport);
			m_CommandList->setGraphicsState(state);
			Interop::TextDrawConstants constants = {};
			constants.World = worldSpace ? draw.World : glm::mat4(1.0f);
			constants.Flags = worldSpace ? Interop::TextFlagWorldSpace : 0u;
			constants.FirstGlyph = draw.FirstGlyph;
			m_CommandList->setPushConstants(&constants, sizeof(constants));
			m_CommandList->draw(nvrhi::DrawArguments().setVertexCount(6).setInstanceCount(draw.GlyphCount));
			m_Stats.DrawCalls++;
		}
	}

}
