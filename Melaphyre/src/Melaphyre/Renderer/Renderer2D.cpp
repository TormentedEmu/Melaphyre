#include "mppch.h"
#include "Renderer2D.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/RenderPassProfiling.h"
#include "Melaphyre/Renderer/RenderScene.h"
#include "Melaphyre/Renderer/RendererContext.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UISystem.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cstddef>
#include <type_traits>

namespace Melaphyre {

	namespace Interop {

		static_assert(sizeof(SpriteInstance) == 80 && std::is_trivially_copyable_v<SpriteInstance>);
		static_assert(offsetof(SpriteInstance, UVRect) == 48 && offsetof(SpriteInstance, Color) == 64);
		static_assert(sizeof(SpriteDrawConstants) == 16);
		static_assert(sizeof(UIQuadInstance) == 96 && std::is_trivially_copyable_v<UIQuadInstance>);
		static_assert(offsetof(UIQuadInstance, Transform) == 32 && offsetof(UIQuadInstance, ClipRect) == 48);
		static_assert(offsetof(UIQuadInstance, Translation) == 64 && offsetof(UIQuadInstance, Color) == 72 && offsetof(UIQuadInstance, Flags) == 76);
		static_assert(offsetof(UIQuadInstance, Fill) == 80);
		static_assert(sizeof(UIDrawConstants) == 80 && offsetof(UIDrawConstants, FirstInstance) == 64);

	}

	namespace {

		// Binding sets unused for this many frames are released (they keep their textures alive).
		constexpr uint64_t BindingSetLifetimeFrames = 120;

		bool IsFiniteMatrix(const glm::mat4& matrix)
		{
			for (int column = 0; column < 4; column++)
			{
				for (int row = 0; row < 4; row++)
				{
					if (!std::isfinite(matrix[column][row]))
						return false;
				}
			}
			return true;
		}

		glm::vec4 LinearColor(const glm::vec4& color)
		{
			const auto channel = [](float value) { return ColorSpace::SrgbToLinear(std::clamp(std::isfinite(value) ? value : 0.0f, 0.0f, 1.0f)); };
			const float alpha = std::isfinite(color.a) ? std::clamp(color.a, 0.0f, 1.0f) : 1.0f;
			return glm::vec4(channel(color.r), channel(color.g), channel(color.b), alpha);
		}

		// The quad (x0, y0, x1, y1) of image space (y down, units relative to the pivot) as an instance:
		// the unit square mapped into the world by `world`. Image y down becomes local y up.
		Interop::SpriteInstance MakeSpriteInstance(const glm::mat4& world, const glm::vec4& rect, const glm::vec4& uvRect, const glm::vec4& color)
		{
			glm::mat4 local(1.0f);
			local[0] = glm::vec4(rect.z - rect.x, 0.0f, 0.0f, 0.0f);
			local[1] = glm::vec4(0.0f, -(rect.w - rect.y), 0.0f, 0.0f);
			local[3] = glm::vec4(rect.x, -rect.y, 0.0f, 1.0f);
			const glm::mat4 quad = world * local;
			Interop::SpriteInstance instance;
			instance.Row0 = glm::vec4(quad[0][0], quad[1][0], quad[2][0], quad[3][0]);
			instance.Row1 = glm::vec4(quad[0][1], quad[1][1], quad[2][1], quad[3][1]);
			instance.Row2 = glm::vec4(quad[0][2], quad[1][2], quad[2][2], quad[3][2]);
			instance.UVRect = uvRect;
			instance.Color = color;
			return instance;
		}

		uint64_t BindingSetKey(const GpuTextureView& texture)
		{
			return (texture.Generation << 1) | (texture.PointFilter ? 1u : 0u);
		}

		// Texture objects are at least 4-byte aligned: the low bit is free for the filter.
		uint64_t TextureObjectKey(const nvrhi::ITexture* texture, bool pointFilter)
		{
			return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(texture)) | (pointFilter ? 1u : 0u);
		}

		uint32_t PackColor(const glm::vec4& color)
		{
			const auto channel = [&](int index) { return static_cast<uint32_t>(std::clamp(color[index], 0.0f, 1.0f) * 255.0f + 0.5f); };
			return channel(0) | (channel(1) << 8) | (channel(2) << 16) | (channel(3) << 24);
		}

		float AlignmentFraction(TextAlignment alignment)
		{
			switch (alignment)
			{
				case TextAlignment::Left: return 0.0f;
				case TextAlignment::Center: return 0.5f;
				case TextAlignment::Right: return 1.0f;
			}
			return 0.0f;
		}

		float AlignmentFraction(TextVerticalAlignment alignment)
		{
			switch (alignment)
			{
				case TextVerticalAlignment::Top: return 0.0f;
				case TextVerticalAlignment::Middle: return 0.5f;
				case TextVerticalAlignment::Bottom: return 1.0f;
			}
			return 0.0f;
		}

		Interop::UIQuadInstance MakeUIQuad(const glm::vec4& rect, const glm::vec4& uvRect, const UIAffine& transform, const UIRect& clip, uint32_t color, uint32_t flags)
		{
			Interop::UIQuadInstance quad = {};
			quad.Rect = rect;
			quad.UVRect = uvRect;
			quad.Transform = glm::vec4(transform.Column0, transform.Column1);
			quad.ClipRect = glm::vec4(clip.Min, clip.Max);
			quad.Translation = transform.Translation;
			quad.Color = color;
			quad.Flags = flags;
			return quad;
		}

	}

	bool SpriteSortKey::Before(const SpriteSortKey& a, const SpriteSortKey& b)
	{
		if (a.SortingLayer != b.SortingLayer)
			return a.SortingLayer < b.SortingLayer;
		if (a.OrderInLayer != b.OrderInLayer)
			return a.OrderInLayer < b.OrderInLayer;
		if (a.ViewDepth != b.ViewDepth)
			return a.ViewDepth > b.ViewDepth;
		if (a.Texture != b.Texture)
			return a.Texture < b.Texture;
		return a.EntityOrder < b.EntityOrder;
	}

	Renderer2D::Renderer2D(RendererContext& context, nvrhi::IBuffer* viewConstants, std::string debugName)
		: m_Context(context), m_ViewConstants(viewConstants), m_DebugName(std::move(debugName))
	{
		m_Ready = CreateDeviceObjects();
		if (!m_Ready)
			MP_CORE_ERROR("{}: the 2D renderer's GPU objects could not be created; sprites are not drawn", m_DebugName);
	}

	Renderer2D::~Renderer2D()
	{
		// Pipelines built with this renderer's layouts would otherwise live as long as the context.
		if (m_SpriteLayout)
			m_Context.GetPipelines().EvictUsing(m_SpriteLayout);
		if (m_UIBindingLayout)
			m_Context.GetPipelines().EvictUsing(m_UIBindingLayout);
	}

	bool Renderer2D::CreateDeviceObjects()
	{
		ShaderLibrary& shaders = m_Context.GetShaders();
		m_SpriteVS = shaders.GetShader("Sprite", nvrhi::ShaderType::Vertex, {});
		m_SpritePS = shaders.GetShader("Sprite", nvrhi::ShaderType::Pixel, {});
		m_UIVS = shaders.GetShader("UI", nvrhi::ShaderType::Vertex, {});
		m_UIPS = shaders.GetShader("UI", nvrhi::ShaderType::Pixel, {});
		if (!m_SpriteVS || !m_SpritePS || !m_UIVS || !m_UIPS || !m_ViewConstants)
			return false;

		RunGpuWork(m_Context.GetDevice(), "Renderer2D::CreateDeviceObjects", [&]() {
			using Item = nvrhi::BindingLayoutItem;
			m_SpriteLayout = m_Context.GetNvrhiDevice()->createBindingLayout(nvrhi::BindingLayoutDesc()
					.setVisibility(nvrhi::ShaderType::AllGraphics)
					.setRegisterSpaceAndDescriptorSet(1)
					.addItem(Item::ConstantBuffer(0))
					.addItem(Item::StructuredBuffer_SRV(0))
					.addItem(Item::Texture_SRV(1))
					.addItem(Item::Sampler(0))
					.addItem(Item::PushConstants(PushConstantSlotWithCB, sizeof(Interop::SpriteDrawConstants))));
			m_UIBindingLayout = m_Context.GetNvrhiDevice()->createBindingLayout(nvrhi::BindingLayoutDesc()
					.setVisibility(nvrhi::ShaderType::AllGraphics)
					.setRegisterSpaceAndDescriptorSet(0)
					.addItem(Item::StructuredBuffer_SRV(0))
					.addItem(Item::Texture_SRV(1))
					.addItem(Item::Sampler(0))
					.addItem(Item::PushConstants(0, sizeof(Interop::UIDrawConstants))));
		});
		return m_SpriteLayout != nullptr && m_UIBindingLayout != nullptr;
	}

	bool Renderer2D::EnsureInstanceCapacity(nvrhi::BufferHandle& buffer, uint32_t& capacity, uint32_t required, uint32_t stride, const char* label)
	{
		if (buffer && capacity >= required)
			return true;
		uint32_t newCapacity = std::max(capacity, 256u);
		while (newCapacity < required)
			newCapacity *= 2;
		nvrhi::BufferHandle created = m_Context.GetDevice().CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} {}", m_DebugName, label), stride, newCapacity));
		if (!created)
			return false;
		buffer = created;
		capacity = newCapacity;
		return true;
	}

	void Renderer2D::BeginFrame()
	{
		m_FrameIndex++;
		m_Stats = {};
		m_SpriteDraws.clear();
		m_SpriteQuads.clear();
		m_SpriteInstances.clear();
		m_SpriteBatches.clear();
		m_ResolvedSprites.clear();
	}

	void Renderer2D::PrepareSprites(Scene& scene, const RenderScene& renderScene, const RenderCamera& camera)
	{
		MP_PROFILE_FUNCTION();

		BeginFrame();
		if (!m_Ready)
			return;

		const entt::registry& registry = scene.GetRegistry();
		const Frustum frustum = camera.GetCullingFrustum();
		for (const SpriteItem& item : renderScene.GetSpriteItems())
		{
			const SpriteRendererComponent* renderer = registry.try_get<SpriteRendererComponent>(item.Entity);
			if (!renderer || !IsFiniteMatrix(item.World))
				continue;
			const ResolvedSprite* resolved = ResolveSprite(renderer->Sprite);
			if (!resolved)
				continue;
			const Sprite* sprite = resolved->Asset.get();
			const glm::vec4 color = LinearColor(renderer->Color);
			if (color.a <= 0.0f)
				continue;

			// The image's rectangle in world units around the pivot, image space (y down).
			const SpriteSpecification& specification = sprite->GetSpecification();
			const bool sliced = renderer->DrawMode == SpriteDrawMode::Sliced;
			glm::vec2 size = sliced ? renderer->Size : sprite->GetWorldSize();
			size = glm::vec2(std::isfinite(size.x) ? std::abs(size.x) : 0.0f, std::isfinite(size.y) ? std::abs(size.y) : 0.0f);
			if (size.x <= 0.0f || size.y <= 0.0f)
				continue;
			const glm::vec2 origin = -specification.Pivot * size;
			const glm::vec4 rect(origin.x, origin.y, origin.x + size.x, origin.y + size.y);

			// Flips mirror about the pivot (the entity's origin), Unity-style.
			const glm::mat4 world = glm::scale(item.World, glm::vec3(renderer->FlipX ? -1.0f : 1.0f, renderer->FlipY ? -1.0f : 1.0f, 1.0f));
			AABB bounds;
			for (int corner = 0; corner < 4; corner++)
			{
				const glm::vec2 point((corner & 1) ? rect.z : rect.x, (corner & 2) ? rect.w : rect.y);
				bounds.Expand(glm::vec3(world * glm::vec4(point.x, -point.y, 0.0f, 1.0f)));
			}
			if (!frustum.Intersects(bounds))
			{
				m_Stats.CulledSprites++;
				continue;
			}

			const GpuTextureView& texture = resolved->Texture;
			SpriteDraw draw;
			draw.Key.SortingLayer = renderer->SortingLayer;
			draw.Key.OrderInLayer = renderer->OrderInLayer;
			draw.Key.ViewDepth = item.ViewDepth;
			draw.Key.Texture = texture.Generation;
			draw.Key.EntityOrder = item.EntityOrder;
			draw.Texture = texture;
			draw.FirstQuad = static_cast<uint32_t>(m_SpriteQuads.size());
			const glm::vec4 uvRect = sprite->GetUVRect();
			if (sliced && sprite->HasBorder())
			{
				m_SliceScratch.clear();
				SpriteGeometry::AppendSliced(rect, uvRect, specification.Border, specification.TextureSize, 1.0f / specification.PixelsPerUnit, true, m_SliceScratch);
				for (const SpriteQuad& quad : m_SliceScratch)
					m_SpriteQuads.push_back(MakeSpriteInstance(world, quad.Rect, quad.UVRect, color));
			}
			else
			{
				m_SpriteQuads.push_back(MakeSpriteInstance(world, rect, uvRect, color));
			}
			draw.QuadCount = static_cast<uint32_t>(m_SpriteQuads.size()) - draw.FirstQuad;
			m_SpriteDraws.push_back(draw);
		}

		std::sort(m_SpriteDraws.begin(), m_SpriteDraws.end(), [](const SpriteDraw& a, const SpriteDraw& b) { return SpriteSortKey::Before(a.Key, b.Key); });
		for (const SpriteDraw& draw : m_SpriteDraws)
		{
			const bool sameTexture = !m_SpriteBatches.empty() && BindingSetKey(m_SpriteBatches.back().Texture) == BindingSetKey(draw.Texture);
			if (!sameTexture)
				m_SpriteBatches.push_back({ draw.Texture, static_cast<uint32_t>(m_SpriteInstances.size()), 0 });
			m_SpriteInstances.insert(m_SpriteInstances.end(), m_SpriteQuads.begin() + draw.FirstQuad, m_SpriteQuads.begin() + draw.FirstQuad + draw.QuadCount);
			m_SpriteBatches.back().InstanceCount += draw.QuadCount;
		}
		m_Stats.Sprites = static_cast<uint32_t>(m_SpriteDraws.size());
		m_Stats.SpriteQuads = static_cast<uint32_t>(m_SpriteInstances.size());
		m_Stats.SpriteBatches = static_cast<uint32_t>(m_SpriteBatches.size());

		if (!m_SpriteInstances.empty())
		{
			const nvrhi::IBuffer* previous = m_SpriteBuffer;
			if (!EnsureInstanceCapacity(m_SpriteBuffer, m_SpriteCapacity, static_cast<uint32_t>(m_SpriteInstances.size()), sizeof(Interop::SpriteInstance), "Sprite Instances"))
			{
				m_SpriteInstances.clear();
				m_SpriteBatches.clear();
			}
			else if (m_SpriteBuffer.Get() != previous)
			{
				m_SpriteSets.clear();
			}
		}
	}

	const Renderer2D::ResolvedSprite* Renderer2D::ResolveSprite(AssetHandle handle)
	{
		auto [entry, inserted] = m_ResolvedSprites.try_emplace(handle);
		if (inserted)
		{
			entry->second.Asset = AssetManager::GetAsset<Sprite>(handle);
			if (entry->second.Asset)
			{
				entry->second.Texture = m_Context.GetResources().GetTextureView(entry->second.Asset->GetTexture());
				// A missing texture was reported by the cache: the sprite keeps its shape in white.
				if (!entry->second.Texture.Texture)
					entry->second.Texture = { m_Context.GetWhiteTexture(), true, 0 };
			}
		}
		return entry->second.Asset ? &entry->second : nullptr;
	}

	void Renderer2D::Upload(nvrhi::ICommandList* commandList)
	{
		if (!m_SpriteInstances.empty())
			commandList->writeBuffer(m_SpriteBuffer, m_SpriteInstances.data(), m_SpriteInstances.size() * sizeof(Interop::SpriteInstance));
		if (!m_UIInstances.empty())
			commandList->writeBuffer(m_UIBuffer, m_UIInstances.data(), m_UIInstances.size() * sizeof(Interop::UIQuadInstance));
	}

	nvrhi::IBindingSet* Renderer2D::GetSpriteBindingSet(const GpuTextureView& texture)
	{
		const uint64_t key = BindingSetKey(texture);
		if (const auto found = m_SpriteSets.find(key); found != m_SpriteSets.end())
		{
			found->second.LastUsedFrame = m_FrameIndex;
			return found->second.Set;
		}
		nvrhi::ISampler* sampler = texture.PointFilter ? m_Context.GetPointClampSampler() : m_Context.GetLinearClampSampler();
		nvrhi::BindingSetHandle set;
		RunGpuWork(m_Context.GetDevice(), "Renderer2D::GetSpriteBindingSet", [&]() {
			set = m_Context.GetNvrhiDevice()->createBindingSet(nvrhi::BindingSetDesc()
																   .addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_ViewConstants))
																   .addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, m_SpriteBuffer))
																   .addItem(nvrhi::BindingSetItem::Texture_SRV(1, texture.Texture))
																   .addItem(nvrhi::BindingSetItem::Sampler(0, sampler))
																   .addItem(nvrhi::BindingSetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::SpriteDrawConstants))),
				m_SpriteLayout);
		});
		if (set)
			m_SpriteSets.emplace(key, CachedBindingSet{ set, m_FrameIndex });
		return set;
	}

	void Renderer2D::PruneBindingSets()
	{
		std::erase_if(m_SpriteSets, [this](const auto& entry) { return entry.second.LastUsedFrame + BindingSetLifetimeFrames < m_FrameIndex; });
		std::erase_if(m_UISets, [this](const auto& entry) { return entry.second.LastUsedFrame + BindingSetLifetimeFrames < m_FrameIndex; });
		std::erase_if(m_UITextCache, [this](const auto& entry) { return entry.second.LastUsedFrame + BindingSetLifetimeFrames < m_FrameIndex; });
	}

	void Renderer2D::RenderSprites(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer)
	{
		if (m_SpriteBatches.empty() || !framebuffer)
			return;
		static const RenderPassId s_Pass("Sprites", ProfileCategory::UI);
		const RenderPassScope passScope(commandList, s_Pass, GetGpuProfiler());
		const nvrhi::FramebufferInfoEx& info = framebuffer->getFramebufferInfo();
		PipelineKey key;
		key.VertexShader = m_SpriteVS;
		key.PixelShader = m_SpritePS;
		key.BindingLayouts[0] = m_SpriteLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Depth = info.depthFormat != nvrhi::Format::UNKNOWN ? DepthMode::TestOnly : DepthMode::None;
		key.Blend[0] = BlendPreset::AlphaBlend;
		key.ColorFormats[0] = info.colorFormats.empty() ? nvrhi::Format::UNKNOWN : info.colorFormats[0];
		key.DepthFormat = info.depthFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context.GetPipelines().Get(key);
		if (!pipeline)
			return;
		const nvrhi::Viewport viewport(static_cast<float>(info.width), static_cast<float>(info.height));
		for (const Batch& batch : m_SpriteBatches)
		{
			nvrhi::IBindingSet* bindings = GetSpriteBindingSet(batch.Texture);
			if (!bindings)
				continue;
			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(bindings);
			state.viewport.addViewportAndScissorRect(viewport);
			commandList->setGraphicsState(state);
			Interop::SpriteDrawConstants constants = {};
			constants.FirstInstance = batch.FirstInstance;
			commandList->setPushConstants(&constants, sizeof(constants));
			commandList->draw(nvrhi::DrawArguments().setVertexCount(6).setInstanceCount(batch.InstanceCount));
		}
	}

	// --- UI ---------------------------------------------------------------------------------------------

	glm::mat4 Renderer2D::MakeScreenToClip(const glm::uvec2& size)
	{
		// Clip-space y points up (the Vulkan back end flips the viewport); canvas y points down.
		const glm::vec2 extent = glm::max(glm::vec2(size), glm::vec2(1.0f));
		glm::mat4 matrix(1.0f);
		matrix[0] = glm::vec4(2.0f / extent.x, 0.0f, 0.0f, 0.0f);
		matrix[1] = glm::vec4(0.0f, -2.0f / extent.y, 0.0f, 0.0f);
		matrix[3] = glm::vec4(-1.0f, 1.0f, 0.0f, 1.0f);
		return matrix;
	}

	glm::mat4 Renderer2D::MakeCanvasToWorld(const glm::uvec2& size)
	{
		constexpr float UnitsPerPixel = 0.01f;
		const glm::vec2 half = glm::vec2(size) * 0.5f;
		glm::mat4 matrix(1.0f);
		matrix[0] = glm::vec4(UnitsPerPixel, 0.0f, 0.0f, 0.0f);
		matrix[1] = glm::vec4(0.0f, -UnitsPerPixel, 0.0f, 0.0f);
		matrix[3] = glm::vec4(-half.x * UnitsPerPixel, half.y * UnitsPerPixel, 0.0f, 1.0f);
		return matrix;
	}

	void Renderer2D::ClearUI()
	{
		m_UILayout.Clear();
		m_UIDrawList.Clear();
		m_UIInstances.clear();
		m_UIBatches.clear();
		m_Stats.Canvases = 0;
		m_Stats.UIElements = 0;
		m_Stats.UICommands = 0;
		m_Stats.UIQuads = 0;
		m_Stats.UIBatches = 0;
		PruneBindingSets();
	}

	uint32_t Renderer2D::AddUITexture(nvrhi::ITexture* texture, bool pointFilter)
	{
		const uint64_t key = TextureObjectKey(texture, pointFilter);
		const auto [entry, inserted] = m_UITextureIndex.try_emplace(key, static_cast<uint32_t>(m_UITextures.size()));
		if (inserted)
			m_UITextures.push_back({ texture, pointFilter });
		return entry->second;
	}

	Renderer2D::UIPrepared Renderer2D::PrepareText(Scene& scene, UIDrawCommand& command)
	{
		UIPrepared prepared;
		const TextRendererComponent* text = scene.GetRegistry().try_get<TextRendererComponent>(command.Entity);
		const GpuFont* font = text ? m_Context.GetResources().GetFont(text->Font) : nullptr;
		const float scale = command.Transform.GetUniformScale();
		if (!font || !std::isfinite(scale) || scale <= 0.0f)
			return prepared;

		// Laid out at the final pixel size; upright, unmirrored, uniformly scaled text snaps to pixels.
		const UIAffine& transform = command.Transform;
		const bool snapped = transform.IsAxisAligned() && transform.Column0.x > 0.0f && std::abs(transform.Column0.x - transform.Column1.y) <= 1e-4f * transform.Column0.x;
		const float fontSize = std::isfinite(text->FontSize) ? std::clamp(text->FontSize, 0.0f, 4096.0f) * scale : 0.0f;
		const glm::vec2 rectPixels = glm::max(command.Rect.GetSize(), glm::vec2(0.0f)) * scale;
		const float maxWidth = text->Wrap ? std::max(rectPixels.x, 1.0f) : 0.0f;
		CachedUIText& cached = m_UITextCache[command.Entity];
		const bool current = cached.Text == text->Text && cached.Font == font->Source->GetHandle() && cached.FontVersion == font->Version && cached.Size == fontSize && cached.MaxWidth == maxWidth &&
			cached.Alignment == text->Alignment && cached.Snap == snapped;
		if (!current)
		{
			cached.Text = text->Text;
			cached.Font = font->Source->GetHandle();
			cached.FontVersion = font->Version;
			cached.Size = fontSize;
			cached.MaxWidth = maxWidth;
			cached.Alignment = text->Alignment;
			cached.Snap = snapped;
			TextLayoutSettings settings;
			settings.Size = fontSize;
			settings.Alignment = text->Alignment;
			settings.SnapToPixels = snapped;
			settings.MaxWidth = maxWidth;
			TextLayout::Layout(*font->Source, text->Text, settings, cached.Block);
		}
		cached.LastUsedFrame = m_FrameIndex;
		if (cached.Block.Glyphs.empty())
			return prepared;

		// The block inside the rect by the alignments (pixels from the rect's top-left corner).
		const glm::vec2 offset((rectPixels.x - cached.Block.Size.x) * AlignmentFraction(text->Alignment), (rectPixels.y - cached.Block.Size.y) * AlignmentFraction(text->VerticalAlignment));
		prepared.Block = &cached.Block;
		prepared.Scale = scale;
		prepared.Snapped = snapped;
		prepared.Texture = AddUITexture(font->Atlas, false);
		UIRect covered;
		if (snapped)
		{
			prepared.Origin = glm::round(transform.Apply(command.Rect.Min) + offset);
			covered = UIRect{ prepared.Origin, prepared.Origin + cached.Block.Size };
		}
		else
		{
			prepared.Origin = offset;
			covered = transform.TransformBounds(UIRect{ command.Rect.Min + offset / scale, command.Rect.Min + (offset + cached.Block.Size) / scale });
		}
		command.Bounds = covered.Intersect(command.Clip);
		prepared.Valid = !command.Bounds.IsEmpty();
		return prepared;
	}

	void Renderer2D::PrepareUI(Scene& scene, const glm::uvec2& screenSize, const glm::mat4& canvasToClip)
	{
		MP_PROFILE_FUNCTION();

		m_UIInstances.clear();
		m_UIBatches.clear();
		m_UITextures.clear();
		m_UITextureIndex.clear();
		m_UIPrepared.clear();
		m_UIKeys.clear();
		m_CanvasToClip = canvasToClip;
		if (!m_Ready)
			return;

		m_UILayout.Resolve(scene, screenSize);
		// While the scene plays, the event system's transitions tint the selectables.
		const UISystem* system = UISystem::Get(scene);
		m_UIDrawList.Build(scene, m_UILayout, system ? &system->GetTints() : nullptr);
		RenderResourceCache& resources = m_Context.GetResources();
		const std::span<UIDrawCommand> commands = m_UIDrawList.GetCommands();
		for (UIDrawCommand& command : commands)
		{
			UIPrepared prepared;
			if (command.Kind == UIDrawKind::Text)
			{
				prepared = PrepareText(scene, command);
			}
			else
			{
				GpuTextureView texture = static_cast<uint64_t>(command.Texture) != 0 ? resources.GetTextureView(command.Texture) : GpuTextureView();
				if (!texture.Texture)
					texture = { m_Context.GetWhiteTexture(), false, 0 };
				prepared.Texture = AddUITexture(texture.Texture, texture.PointFilter);
				prepared.Valid = !command.Bounds.IsEmpty();
			}
			m_UIPrepared.push_back(prepared);
			m_UIKeys.push_back(prepared.Texture);
		}

		UIDrawList::ComputeBatchOrder(commands, m_UIKeys, m_UIOrder, m_UIDepths);
		uint32_t drawn = 0;
		for (uint32_t index : m_UIOrder)
		{
			const UIPrepared& prepared = m_UIPrepared[index];
			if (!prepared.Valid)
				continue;
			drawn++;
			if (m_UIBatches.empty() || m_UIBatches.back().Texture != prepared.Texture)
				m_UIBatches.push_back({ prepared.Texture, static_cast<uint32_t>(m_UIInstances.size()), 0 });
			const size_t before = m_UIInstances.size();
			EmitUICommand(commands[index], prepared);
			m_UIBatches.back().InstanceCount += static_cast<uint32_t>(m_UIInstances.size() - before);
		}
		std::erase_if(m_UIBatches, [](const UIBatch& batch) { return batch.InstanceCount == 0; });

		m_Stats.Canvases = static_cast<uint32_t>(m_UILayout.GetCanvases().size());
		m_Stats.UIElements = static_cast<uint32_t>(m_UILayout.GetElements().size());
		m_Stats.UICommands = drawn;
		m_Stats.UIQuads = static_cast<uint32_t>(m_UIInstances.size());
		m_Stats.UIBatches = static_cast<uint32_t>(m_UIBatches.size());

		if (!m_UIInstances.empty())
		{
			const nvrhi::IBuffer* previous = m_UIBuffer;
			if (!EnsureInstanceCapacity(m_UIBuffer, m_UICapacity, static_cast<uint32_t>(m_UIInstances.size()), sizeof(Interop::UIQuadInstance), "UI Quads"))
			{
				m_UIInstances.clear();
				m_UIBatches.clear();
				m_Stats.UIBatches = 0;
			}
			else if (m_UIBuffer.Get() != previous)
			{
				m_UISets.clear();
			}
		}
		PruneBindingSets();
	}

	void Renderer2D::EmitUICommand(const UIDrawCommand& command, const UIPrepared& prepared)
	{
		const uint32_t color = PackColor(command.Color);
		if (command.Kind == UIDrawKind::Image)
		{
			uint32_t flags = 0;
			glm::vec4 fill(1.0f, 0.0f, 0.0f, 0.0f);
			if (command.Radial.Enabled)
			{
				flags |= Interop::UIQuadFlagRadialFill | (command.Radial.Clockwise ? Interop::UIQuadFlagClockwise : 0u);
				fill = glm::vec4(command.Radial.Amount, command.Radial.StartAngle, 0.0f, 0.0f);
			}
			const std::span<const SpriteQuad> quads = m_UIDrawList.GetQuads().subspan(command.FirstQuad, command.QuadCount);
			for (const SpriteQuad& quad : quads)
			{
				Interop::UIQuadInstance instance = MakeUIQuad(quad.Rect, quad.UVRect, command.Transform, command.Clip, color, flags);
				instance.Fill = fill;
				m_UIInstances.push_back(instance);
			}
			return;
		}

		// Text: glyphs in canvas pixels (snapped) or in element units through the element's transform.
		const UIAffine identity;
		for (const LaidOutGlyph& glyph : prepared.Block->Glyphs)
		{
			const glm::vec4 rect = glyph.Rect + glm::vec4(prepared.Origin, prepared.Origin);
			if (prepared.Snapped)
				m_UIInstances.push_back(MakeUIQuad(rect, glyph.UVRect, identity, command.Clip, color, Interop::UIQuadFlagText));
			else
				m_UIInstances.push_back(MakeUIQuad(glm::vec4(command.Rect.Min, command.Rect.Min) + rect / prepared.Scale, glyph.UVRect, command.Transform, command.Clip, color, Interop::UIQuadFlagText));
		}
	}

	nvrhi::IBindingSet* Renderer2D::GetUIBindingSet(const UITexture& texture)
	{
		const uint64_t key = TextureObjectKey(texture.Texture, texture.PointFilter);
		if (const auto found = m_UISets.find(key); found != m_UISets.end())
		{
			found->second.LastUsedFrame = m_FrameIndex;
			return found->second.Set;
		}
		nvrhi::ISampler* sampler = texture.PointFilter ? m_Context.GetPointClampSampler() : m_Context.GetLinearClampSampler();
		nvrhi::BindingSetHandle set;
		RunGpuWork(m_Context.GetDevice(), "Renderer2D::GetUIBindingSet", [&]() {
			set = m_Context.GetNvrhiDevice()->createBindingSet(nvrhi::BindingSetDesc()
																   .addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, m_UIBuffer))
																   .addItem(nvrhi::BindingSetItem::Texture_SRV(1, texture.Texture))
																   .addItem(nvrhi::BindingSetItem::Sampler(0, sampler))
																   .addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(Interop::UIDrawConstants))),
				m_UIBindingLayout);
		});
		if (set)
			m_UISets.emplace(key, CachedBindingSet{ set, m_FrameIndex });
		return set;
	}

	void Renderer2D::RenderUI(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer)
	{
		if (m_UIBatches.empty() || !framebuffer)
			return;
		static const RenderPassId s_Pass("Canvases", ProfileCategory::UI);
		const RenderPassScope passScope(commandList, s_Pass, GetGpuProfiler());
		const nvrhi::FramebufferInfoEx& info = framebuffer->getFramebufferInfo();
		PipelineKey key;
		key.VertexShader = m_UIVS;
		key.PixelShader = m_UIPS;
		key.BindingLayouts[0] = m_UIBindingLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Depth = info.depthFormat != nvrhi::Format::UNKNOWN ? DepthMode::TestOnly : DepthMode::None;
		key.Blend[0] = BlendPreset::AlphaBlend;
		key.ColorFormats[0] = info.colorFormats.empty() ? nvrhi::Format::UNKNOWN : info.colorFormats[0];
		key.DepthFormat = info.depthFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context.GetPipelines().Get(key);
		if (!pipeline)
			return;
		const nvrhi::Viewport viewport(static_cast<float>(info.width), static_cast<float>(info.height));
		for (const UIBatch& batch : m_UIBatches)
		{
			nvrhi::IBindingSet* bindings = GetUIBindingSet(m_UITextures[batch.Texture]);
			if (!bindings)
				continue;
			nvrhi::GraphicsState state;
			state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(bindings);
			state.viewport.addViewportAndScissorRect(viewport);
			commandList->setGraphicsState(state);
			Interop::UIDrawConstants constants = {};
			constants.CanvasToClip = m_CanvasToClip;
			constants.FirstInstance = batch.FirstInstance;
			commandList->setPushConstants(&constants, sizeof(constants));
			commandList->draw(nvrhi::DrawArguments().setVertexCount(6).setInstanceCount(batch.InstanceCount));
		}
	}

}
