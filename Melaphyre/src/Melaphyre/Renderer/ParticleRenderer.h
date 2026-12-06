#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"

#include "ShaderInterop/Particles.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class RenderScene;
	class RendererContext;
	class Scene;

	struct ParticleRendererStats
	{
		uint32_t Systems = 0;       // emitters drawn
		uint32_t Particles = 0;     // instances drawn
		uint32_t Draws = 0;         // draw calls
		uint32_t CulledSystems = 0; // outside the view
	};

	// One emitter's draw: its instances (in draw order) and its renderer settings.
	struct ParticleBatch
	{
		GpuTextureView Texture;
		ParticleBlendMode Blend = ParticleBlendMode::Alpha;
		ParticleRenderMode Mode = ParticleRenderMode::Billboard;
		float Intensity = 1.0f;
		float LengthScale = 2.0f;
		float SpeedScale = 0.0f;
		uint32_t FirstInstance = 0;
		uint32_t InstanceCount = 0;
		float ViewDepth = 0.0f;  // of the emitter's world bounds' centre: interleaves with transparent meshes
		uint32_t EntityOrder = 0; // hierarchy order (ties)
	};

	// The particles of one SceneRenderer (Docs/Design/Particles.md §6): every visible emitter's simulation
	// becomes instances in one structured buffer per frame (world positions, sorted back to front per emitter
	// when blended), drawn with one instanced draw per emitter in the transparent stage. Main thread only;
	// needs Renderer::Init().
	class ParticleRenderer
	{
	public:
		// `viewConstants` is the owning SceneRenderer's view buffer (the camera).
		ParticleRenderer(RendererContext& context, nvrhi::IBuffer* viewConstants, std::string debugName);
		~ParticleRenderer();

		ParticleRenderer(const ParticleRenderer&) = delete;
		ParticleRenderer& operator=(const ParticleRenderer&) = delete;

		// False when the GPU objects could not be created (logged): nothing is drawn.
		bool IsReady() const { return m_Ready; }

		// CPU work of a frame: culls, orders and writes the instances of the extraction's particle systems;
		// the batches come out back to front.
		void Prepare(Scene& scene, const RenderScene& renderScene, const RenderCamera& camera);
		// Writes the frame's instances; call before any render pass of the frame's command list.
		void Upload(nvrhi::ICommandList* commandList);
		// Draws batch `index` into `framebuffer` (HDR colour with depth, tested and not written).
		void Render(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer, uint32_t index);

		std::span<const ParticleBatch> GetBatches() const { return m_Batches; }
		// The instances of the last Prepare(), batch after batch (tests).
		std::span<const Interop::ParticleInstance> GetInstances() const { return m_Instances; }
		const ParticleRendererStats& GetStats() const { return m_Stats; }

		// The frames of a texture sheet: the UV rectangles (u0, v0, u1, v1) of the texture's sprites in grid
		// order (Sprite0, Sprite1, ...), its single sprite, or the whole texture.
		static std::vector<glm::vec4> FindSheetFrames(AssetHandle texture);
	private:
		struct CachedBindingSet
		{
			nvrhi::BindingSetHandle Set;
			uint64_t LastUsedFrame = 0;
		};
		struct CachedFrames
		{
			uint64_t Generation = 0; // the asset manager's generation when the frames were read
			uint64_t LastUsedFrame = 0;
			std::vector<glm::vec4> Frames;
		};

		bool CreateDeviceObjects();
		bool EnsureInstanceCapacity(uint32_t required);
		nvrhi::IBindingSet* GetBindingSet(const GpuTextureView& texture);
		const std::vector<glm::vec4>& GetFrames(AssetHandle texture);
		// Fills m_Order with the draw order of `count` particles (indices into the simulation's arrays):
		// emission order, reversed, or back to front by m_Depths.
		void OrderParticles(uint32_t count, bool backToFront, bool reversed);
	private:
		RendererContext& m_Context;
		nvrhi::IBuffer* m_ViewConstants = nullptr;
		std::string m_DebugName;
		bool m_Ready = false;
		uint64_t m_FrameIndex = 0;

		nvrhi::ShaderHandle m_VertexShader;
		nvrhi::ShaderHandle m_PixelShader;
		nvrhi::BindingLayoutHandle m_Layout;
		nvrhi::BufferHandle m_InstanceBuffer;
		uint32_t m_Capacity = 0;
		// Per texture and filter: a set keeps its texture alive, so unused ones are pruned.
		std::unordered_map<uint64_t, CachedBindingSet> m_BindingSets;
		std::unordered_map<AssetHandle, CachedFrames> m_Frames;

		std::vector<Interop::ParticleInstance> m_Instances;
		std::vector<ParticleBatch> m_Batches;
		// Scratch of the per-emitter ordering, kept between frames.
		std::vector<float> m_Depths;
		std::vector<uint32_t> m_Order;
		std::vector<uint32_t> m_OrderScratch;
		std::vector<uint32_t> m_Keys;
		std::vector<uint32_t> m_KeysScratch;
		ParticleRendererStats m_Stats;
	};

}
