#include "mppch.h"
#include "ParticleRenderer.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/RenderScene.h"
#include "Melaphyre/Renderer/RendererContext.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"
#include "Melaphyre/Scene/Scene.h"

#include <nvrhi/utils.h>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace Melaphyre {

	namespace Interop {

		static_assert(sizeof(ParticleInstance) == 48 && std::is_trivially_copyable_v<ParticleInstance>);
		static_assert(offsetof(ParticleInstance, Size) == 12 && offsetof(ParticleInstance, Velocity) == 16 && offsetof(ParticleInstance, Rotation) == 28);
		static_assert(offsetof(ParticleInstance, Color) == 32 && offsetof(ParticleInstance, UV0) == 36 && offsetof(ParticleInstance, UV1) == 40);
		static_assert(sizeof(ParticleDrawConstants) == 32 && offsetof(ParticleDrawConstants, Intensity) == 12 && offsetof(ParticleDrawConstants, SpeedScale) == 20);

	}

	namespace {

		// Binding sets and sheet frames unused for this many frames are released (sets keep textures alive).
		constexpr uint64_t CacheLifetimeFrames = 120;

		uint64_t BindingSetKey(const GpuTextureView& texture)
		{
			return (texture.Generation << 1) | (texture.PointFilter ? 1u : 0u);
		}

		// Floats as unsigned integers in the same order (negative ones flipped), for radix sorting.
		uint32_t SortableKey(float value)
		{
			const uint32_t bits = std::bit_cast<uint32_t>(value);
			return (bits & 0x80000000u) != 0 ? ~bits : bits | 0x80000000u;
		}

		uint32_t PackUV(float u, float v)
		{
			const auto unorm = [](float value) { return static_cast<uint32_t>(std::clamp(std::isfinite(value) ? value : 0.0f, 0.0f, 1.0f) * 65535.0f + 0.5f); };
			return unorm(u) | (unorm(v) << 16u);
		}

		uint32_t ParticleMode(ParticleRenderMode mode)
		{
			switch (mode)
			{
				case ParticleRenderMode::Billboard: return Interop::ParticleModeBillboard;
				case ParticleRenderMode::StretchedBillboard: return Interop::ParticleModeStretched;
				case ParticleRenderMode::HorizontalBillboard: return Interop::ParticleModeHorizontal;
				case ParticleRenderMode::VerticalBillboard: return Interop::ParticleModeVertical;
			}
			return Interop::ParticleModeBillboard;
		}

		float Finite(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		// Which frame of a texture sheet a particle shows (Docs/Design/Particles.md §6).
		struct SheetSettings
		{
			bool Enabled = false;
			uint32_t Start = 0;
			uint32_t Count = 1;
			bool FramesPerSecond = false;
			float Cycles = 1.0f;
			float Rate = 30.0f;
			bool RandomStart = false;

			uint32_t FrameOf(float age, float lifetime, float random) const
			{
				float progress = 0.0f;
				if (FramesPerSecond)
					progress = age * Rate;
				else if (lifetime > 0.0f)
					progress = age / lifetime * Cycles * static_cast<float>(Count);
				const float offset = RandomStart ? std::floor(random * static_cast<float>(Count)) : 0.0f;
				const double frame = std::floor(static_cast<double>(std::max(progress, 0.0f)) + static_cast<double>(offset));
				return Start + static_cast<uint32_t>(std::fmod(frame, static_cast<double>(Count)));
			}
		};

		SheetSettings MakeSheet(const ParticleSystemComponent& component, size_t frames)
		{
			SheetSettings sheet;
			if (!component.TextureSheetEnabled || frames == 0)
				return sheet;
			const uint32_t total = static_cast<uint32_t>(std::min<size_t>(frames, 65536));
			sheet.Enabled = true;
			sheet.Start = std::min(component.TextureSheetStartFrame, total - 1);
			const uint32_t available = total - sheet.Start;
			sheet.Count = component.TextureSheetFrameCount == 0 ? available : std::min(component.TextureSheetFrameCount, available);
			sheet.FramesPerSecond = component.TextureSheetTimeMode == ParticleTimeMode::FPS;
			sheet.Cycles = std::clamp(Finite(component.TextureSheetCycles, 1.0f), 0.0f, 10000.0f);
			sheet.Rate = std::clamp(Finite(component.TextureSheetFPS, 30.0f), 0.0f, 1000.0f);
			sheet.RandomStart = component.TextureSheetRandomStartFrame;
			return sheet;
		}

	}

	ParticleRenderer::ParticleRenderer(RendererContext& context, nvrhi::IBuffer* viewConstants, std::string debugName)
		: m_Context(context), m_ViewConstants(viewConstants), m_DebugName(std::move(debugName))
	{
		m_Ready = CreateDeviceObjects();
		if (!m_Ready)
			MP_CORE_ERROR("{}: the particle renderer's GPU objects could not be created; particles are not drawn", m_DebugName);
	}

	ParticleRenderer::~ParticleRenderer()
	{
		// Pipelines built with this renderer's layout would otherwise live as long as the context.
		if (m_Layout)
			m_Context.GetPipelines().EvictUsing(m_Layout);
	}

	bool ParticleRenderer::CreateDeviceObjects()
	{
		ShaderLibrary& shaders = m_Context.GetShaders();
		m_VertexShader = shaders.GetShader("Particles", nvrhi::ShaderType::Vertex, {});
		m_PixelShader = shaders.GetShader("Particles", nvrhi::ShaderType::Pixel, {});
		if (!m_VertexShader || !m_PixelShader || !m_ViewConstants)
			return false;
		RunGpuWork(m_Context.GetDevice(), "ParticleRenderer::CreateDeviceObjects", [&]() {
			using Item = nvrhi::BindingLayoutItem;
			m_Layout = m_Context.GetNvrhiDevice()->createBindingLayout(nvrhi::BindingLayoutDesc()
					.setVisibility(nvrhi::ShaderType::AllGraphics)
					.setRegisterSpaceAndDescriptorSet(1)
					.addItem(Item::ConstantBuffer(0))
					.addItem(Item::StructuredBuffer_SRV(0))
					.addItem(Item::Texture_SRV(1))
					.addItem(Item::Sampler(0))
					.addItem(Item::PushConstants(PushConstantSlotWithCB, sizeof(Interop::ParticleDrawConstants))));
		});
		return m_Layout != nullptr;
	}

	bool ParticleRenderer::EnsureInstanceCapacity(uint32_t required)
	{
		if (m_InstanceBuffer && m_Capacity >= required)
			return true;
		uint32_t capacity = std::max(m_Capacity, 1024u);
		while (capacity < required)
			capacity = capacity > 0x7FFFFFFFu ? required : capacity * 2;
		nvrhi::BufferHandle created = m_Context.GetDevice().CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} Particle Instances", m_DebugName), sizeof(Interop::ParticleInstance), capacity));
		if (!created)
			return false;
		m_InstanceBuffer = created;
		m_Capacity = capacity;
		// Every set references the old buffer.
		m_BindingSets.clear();
		return true;
	}

	std::vector<glm::vec4> ParticleRenderer::FindSheetFrames(AssetHandle texture)
	{
		std::vector<glm::vec4> frames;
		AssetManagerBase& assets = AssetManager::GetActive();
		if (const AssetRecord* record = assets.GetRegistry().FindRecord(texture))
		{
			// "Sprite" (SpriteMode Single) is frame 0, "Sprite<i>" (Grid) frame i.
			std::vector<std::pair<uint32_t, AssetHandle>> sprites;
			for (const SubAssetEntry& entry : record->SubAssets)
			{
				if (entry.Type != AssetType::Sprite || !entry.Key.starts_with("Sprite"))
					continue;
				const std::string_view digits = std::string_view(entry.Key).substr(6);
				uint32_t index = 0;
				if (!digits.empty())
				{
					const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
					if (error != std::errc() || end != digits.data() + digits.size())
						continue;
				}
				sprites.emplace_back(index, entry.Handle);
			}
			std::sort(sprites.begin(), sprites.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
			for (const auto& [index, handle] : sprites)
			{
				if (const Ref<Sprite> sprite = assets.GetAsset<Sprite>(handle))
					frames.push_back(sprite->GetUVRect());
			}
		}
		if (frames.empty())
			frames.emplace_back(0.0f, 0.0f, 1.0f, 1.0f);
		return frames;
	}

	const std::vector<glm::vec4>& ParticleRenderer::GetFrames(AssetHandle texture)
	{
		const uint64_t generation = AssetManager::GetActive().GetGeneration();
		CachedFrames& cached = m_Frames[texture];
		if (cached.Frames.empty() || cached.Generation != generation)
		{
			cached.Frames = FindSheetFrames(texture);
			cached.Generation = generation;
		}
		cached.LastUsedFrame = m_FrameIndex;
		return cached.Frames;
	}

	void ParticleRenderer::OrderParticles(uint32_t count, bool backToFront, bool reversed)
	{
		m_Order.resize(count);
		for (uint32_t i = 0; i < count; i++)
			m_Order[i] = reversed ? count - 1 - i : i;
		if (!backToFront || count < 2)
			return;
		// A stable least-significant-digit radix sort on the depth, largest first (ties keep emission order).
		m_Keys.resize(count);
		m_KeysScratch.resize(count);
		m_OrderScratch.resize(count);
		for (uint32_t i = 0; i < count; i++)
			m_Keys[i] = ~SortableKey(m_Depths[i]);
		for (uint32_t shift = 0; shift < 32; shift += 8)
		{
			std::array<uint32_t, 257> offsets = {};
			for (uint32_t key : m_Keys)
				offsets[((key >> shift) & 0xFFu) + 1]++;
			if (offsets[((m_Keys[0] >> shift) & 0xFFu) + 1] == count)
				continue; // every key has this digit: the pass would change nothing
			for (size_t bucket = 1; bucket < offsets.size(); bucket++)
				offsets[bucket] += offsets[bucket - 1];
			for (uint32_t i = 0; i < count; i++)
			{
				const uint32_t target = offsets[(m_Keys[i] >> shift) & 0xFFu]++;
				m_KeysScratch[target] = m_Keys[i];
				m_OrderScratch[target] = m_Order[i];
			}
			m_Keys.swap(m_KeysScratch);
			m_Order.swap(m_OrderScratch);
		}
	}

	void ParticleRenderer::Prepare(Scene& scene, const RenderScene& renderScene, const RenderCamera& camera)
	{
		MP_PROFILE_FUNCTION();

		m_FrameIndex++;
		m_Stats = {};
		m_Instances.clear();
		m_Batches.clear();
		std::erase_if(m_BindingSets, [this](const auto& entry) { return entry.second.LastUsedFrame + CacheLifetimeFrames < m_FrameIndex; });
		std::erase_if(m_Frames, [this](const auto& entry) { return entry.second.LastUsedFrame + CacheLifetimeFrames < m_FrameIndex; });
		if (!m_Ready)
			return;

		const entt::registry& registry = scene.GetRegistry();
		const Frustum frustum = camera.GetCullingFrustum();
		for (const ParticleItem& item : renderScene.GetParticleItems())
		{
			const ParticleSystemComponent* component = registry.try_get<ParticleSystemComponent>(item.Entity);
			const ParticleSystemState* state = registry.try_get<ParticleSystemState>(item.Entity);
			if (!component || !state || !state->Simulation)
				continue;
			const ParticleSimulation& simulation = *state->Simulation;
			const uint32_t count = simulation.GetCount();
			if (count == 0 || !simulation.GetBounds().IsValid())
				continue;
			const bool local = simulation.GetSpace() == ParticleSimulationSpace::Local;
			const AABB bounds = local ? simulation.GetBounds().Transformed(item.World) : simulation.GetBounds();
			if (!frustum.Intersects(bounds))
			{
				m_Stats.CulledSystems++;
				continue;
			}

			// Positions and velocities to the world; local sizes follow the entity's (uniform) scale.
			const glm::mat4& world = local ? item.World : glm::mat4(1.0f);
			const glm::mat3 basis(world);
			const float scale = local ? Finite(std::cbrt(std::abs(glm::determinant(basis))), 1.0f) : 1.0f;
			const std::span<const glm::vec3> positions = simulation.GetPositions();
			const std::span<const glm::vec3> velocities = simulation.GetVelocities();
			const std::span<const float> sizes = simulation.GetSizes();
			const std::span<const float> rotations = simulation.GetRotations();
			const std::span<const uint32_t> colors = simulation.GetColors();
			const std::span<const float> ages = simulation.GetAges();
			const std::span<const float> lifetimes = simulation.GetLifetimes();
			const std::span<const float> randoms = simulation.GetRandoms();
			const glm::vec3 linear = simulation.GetLinearVelocity();

			const bool additive = component->BlendMode == ParticleBlendMode::Additive;
			const bool byDistance = !additive && component->SortMode == ParticleSortMode::ByDistance;
			m_Depths.resize(byDistance ? count : 0);
			for (uint32_t i = 0; byDistance && i < count; i++)
				m_Depths[i] = glm::dot(glm::vec3(world * glm::vec4(positions[i], 1.0f)) - camera.Position, camera.Forward);
			OrderParticles(count, byDistance, !additive && component->SortMode == ParticleSortMode::OldestInFront);

			GpuTextureView texture = m_Context.GetResources().GetTextureView(component->Texture);
			// No texture (or a missing one, reported by the cache): plain squares.
			if (!texture.Texture)
				texture = { m_Context.GetWhiteTexture(), true, 0 };
			const std::vector<glm::vec4>* frames = component->TextureSheetEnabled ? &GetFrames(component->Texture) : nullptr;
			const SheetSettings sheet = MakeSheet(*component, frames ? frames->size() : 0);
			const glm::vec4 wholeTexture(0.0f, 0.0f, 1.0f, 1.0f);

			ParticleBatch batch;
			batch.Texture = texture;
			batch.Blend = component->BlendMode;
			batch.Mode = component->RenderMode;
			batch.Intensity = std::clamp(Finite(component->Intensity, 1.0f), 0.0f, 1000.0f);
			batch.LengthScale = std::clamp(Finite(component->LengthScale, 2.0f), 0.0f, 1000.0f);
			batch.SpeedScale = std::clamp(Finite(component->SpeedScale, 0.0f), 0.0f, 1000.0f);
			batch.FirstInstance = static_cast<uint32_t>(m_Instances.size());
			batch.InstanceCount = count;
			batch.ViewDepth = glm::dot(bounds.GetCenter() - camera.Position, camera.Forward);
			batch.EntityOrder = item.EntityOrder;
			m_Instances.resize(m_Instances.size() + count);
			Interop::ParticleInstance* out = m_Instances.data() + batch.FirstInstance;
			for (uint32_t k = 0; k < count; k++)
			{
				const uint32_t i = m_Order[k];
				const glm::vec4 uv = sheet.Enabled ? (*frames)[sheet.FrameOf(ages[i], lifetimes[i], randoms[i])] : wholeTexture;
				Interop::ParticleInstance& instance = out[k];
				instance.Position = glm::vec3(world * glm::vec4(positions[i], 1.0f));
				// Sizes are bounded by the simulation; a huge entity scale must not make them infinite either.
				instance.Size = Finite(sizes[i] * scale, 0.0f);
				instance.Velocity = basis * (velocities[i] + linear);
				instance.Rotation = rotations[i];
				instance.Color = colors[i];
				instance.UV0 = PackUV(uv.x, uv.y);
				instance.UV1 = PackUV(uv.z, uv.w);
				instance.Padding0 = 0;
			}
			m_Batches.push_back(batch);
			m_Stats.Systems++;
			m_Stats.Particles += count;
		}

		// Back to front, ties in hierarchy order: the transparent stage interleaves them with meshes.
		std::sort(m_Batches.begin(), m_Batches.end(), [](const ParticleBatch& a, const ParticleBatch& b) {
			if (a.ViewDepth != b.ViewDepth)
				return a.ViewDepth > b.ViewDepth;
			return a.EntityOrder < b.EntityOrder;
		});
		if (!m_Instances.empty() && !EnsureInstanceCapacity(static_cast<uint32_t>(m_Instances.size())))
		{
			m_Instances.clear();
			m_Batches.clear();
			m_Stats.Systems = 0;
			m_Stats.Particles = 0;
		}
		m_Stats.Draws = static_cast<uint32_t>(m_Batches.size());
	}

	void ParticleRenderer::Upload(nvrhi::ICommandList* commandList)
	{
		if (!m_Instances.empty() && m_InstanceBuffer)
			commandList->writeBuffer(m_InstanceBuffer, m_Instances.data(), m_Instances.size() * sizeof(Interop::ParticleInstance));
	}

	nvrhi::IBindingSet* ParticleRenderer::GetBindingSet(const GpuTextureView& texture)
	{
		const uint64_t key = BindingSetKey(texture);
		if (const auto found = m_BindingSets.find(key); found != m_BindingSets.end())
		{
			found->second.LastUsedFrame = m_FrameIndex;
			return found->second.Set;
		}
		nvrhi::ISampler* sampler = texture.PointFilter ? m_Context.GetPointClampSampler() : m_Context.GetLinearClampSampler();
		nvrhi::BindingSetHandle set;
		RunGpuWork(m_Context.GetDevice(), "ParticleRenderer::GetBindingSet", [&]() {
			set = m_Context.GetNvrhiDevice()->createBindingSet(nvrhi::BindingSetDesc()
																   .addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_ViewConstants))
																   .addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, m_InstanceBuffer))
																   .addItem(nvrhi::BindingSetItem::Texture_SRV(1, texture.Texture))
																   .addItem(nvrhi::BindingSetItem::Sampler(0, sampler))
																   .addItem(nvrhi::BindingSetItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::ParticleDrawConstants))),
				m_Layout);
		});
		if (set)
			m_BindingSets.emplace(key, CachedBindingSet{ set, m_FrameIndex });
		return set;
	}

	void ParticleRenderer::Render(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer, uint32_t index)
	{
		if (index >= m_Batches.size() || !framebuffer || !m_InstanceBuffer)
			return;
		const ParticleBatch& batch = m_Batches[index];
		const nvrhi::FramebufferInfoEx& info = framebuffer->getFramebufferInfo();
		const bool additive = batch.Blend == ParticleBlendMode::Additive;
		PipelineKey key;
		key.VertexShader = m_VertexShader;
		key.PixelShader = m_PixelShader;
		key.BindingLayouts[0] = m_Layout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.Depth = info.depthFormat != nvrhi::Format::UNKNOWN ? DepthMode::TestOnly : DepthMode::None;
		key.Blend[0] = additive ? BlendPreset::Additive : BlendPreset::AlphaBlend;
		key.ColorFormats[0] = info.colorFormats.empty() ? nvrhi::Format::UNKNOWN : info.colorFormats[0];
		key.DepthFormat = info.depthFormat;
		nvrhi::IGraphicsPipeline* pipeline = m_Context.GetPipelines().Get(key);
		nvrhi::IBindingSet* bindings = pipeline ? GetBindingSet(batch.Texture) : nullptr;
		if (!bindings)
			return;
		nvrhi::utils::ScopedMarker marker(commandList, "Particles");
		nvrhi::GraphicsState state;
		state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(bindings);
		state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(info.width), static_cast<float>(info.height)));
		commandList->setGraphicsState(state);
		Interop::ParticleDrawConstants constants = {};
		constants.FirstInstance = batch.FirstInstance;
		constants.Mode = ParticleMode(batch.Mode);
		constants.Flags = additive ? Interop::ParticleFlagAdditive : 0u;
		constants.Intensity = batch.Intensity;
		constants.LengthScale = batch.LengthScale;
		constants.SpeedScale = batch.SpeedScale;
		commandList->setPushConstants(&constants, sizeof(constants));
		commandList->draw(nvrhi::DrawArguments().setVertexCount(6).setInstanceCount(batch.InstanceCount));
	}

}
