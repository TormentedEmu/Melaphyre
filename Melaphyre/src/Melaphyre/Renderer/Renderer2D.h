#pragma once

#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"

#include "ShaderInterop/Renderer2D.h"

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

	struct Renderer2DStats
	{
		uint32_t Sprites = 0;       // drawn after culling
		uint32_t SpriteQuads = 0;   // instances (a sliced sprite has up to nine)
		uint32_t SpriteBatches = 0; // draw calls
		uint32_t CulledSprites = 0;
	};

	// The order of one sprite (Docs/Design/UI.md §4.5): SortingLayer, OrderInLayer, view depth back to
	// front, texture (so ties batch), hierarchy order.
	struct SpriteSortKey
	{
		int32_t SortingLayer = 0;
		int32_t OrderInLayer = 0;
		float ViewDepth = 0.0f;
		uint64_t Texture = 0; // the texture's GPU generation
		uint32_t EntityOrder = 0;

		// True when `a` draws before `b`.
		static bool Before(const SpriteSortKey& a, const SpriteSortKey& b);
	};

	// The batched 2D renderer of one SceneRenderer (Docs/Design/UI.md §9): sprites become instanced
	// quads in one structured buffer per frame, drawn in sort order with one draw call per run of
	// quads that share a texture. Main thread only; needs Renderer::Init().
	class Renderer2D
	{
	public:
		// `viewConstants` is the owning SceneRenderer's view buffer (the camera of world sprites).
		Renderer2D(RendererContext& context, nvrhi::IBuffer* viewConstants, std::string debugName);
		~Renderer2D();

		Renderer2D(const Renderer2D&) = delete;
		Renderer2D& operator=(const Renderer2D&) = delete;

		// False when the GPU objects could not be created (logged): nothing is drawn.
		bool IsReady() const { return m_Ready; }

		// CPU work of a frame: the scene's sprites (from the extraction) culled, sorted and batched.
		void PrepareSprites(Scene& scene, const RenderScene& renderScene, const RenderCamera& camera);
		// Writes the frame's instances; call before any render pass of the frame's command list.
		void Upload(nvrhi::ICommandList* commandList);
		// Draws the sprites into `framebuffer` (HDR colour with a depth attachment, tested, not written).
		void RenderSprites(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer);

		bool HasSprites() const { return !m_SpriteBatches.empty(); }
		const Renderer2DStats& GetStats() const { return m_Stats; }
		// The quads of the last PrepareSprites() in draw order (tests).
		std::span<const Interop::SpriteInstance> GetSpriteInstances() const { return m_SpriteInstances; }
	private:
		struct SpriteDraw
		{
			SpriteSortKey Key;
			GpuTextureView Texture;
			uint32_t FirstQuad = 0; // into m_SpriteQuads
			uint32_t QuadCount = 0;
		};
		struct Batch
		{
			GpuTextureView Texture;
			uint32_t FirstInstance = 0;
			uint32_t InstanceCount = 0;
		};
		struct CachedBindingSet
		{
			nvrhi::BindingSetHandle Set;
			uint64_t LastUsedFrame = 0;
		};
		// A sprite asset and its texture, looked up once per frame however many renderers use it.
		struct ResolvedSprite
		{
			Ref<Sprite> Asset;
			GpuTextureView Texture;
		};

		bool CreateDeviceObjects();
		bool EnsureInstanceCapacity(nvrhi::BufferHandle& buffer, uint32_t& capacity, uint32_t required, uint32_t stride, const char* label);
		nvrhi::IBindingSet* GetSpriteBindingSet(const GpuTextureView& texture);
		const ResolvedSprite* ResolveSprite(AssetHandle handle);
		void PruneBindingSets();
	private:
		RendererContext& m_Context;
		nvrhi::IBuffer* m_ViewConstants = nullptr;
		std::string m_DebugName;
		bool m_Ready = false;
		uint64_t m_FrameIndex = 0;

		nvrhi::ShaderHandle m_SpriteVS;
		nvrhi::ShaderHandle m_SpritePS;
		nvrhi::BindingLayoutHandle m_SpriteLayout;
		nvrhi::BufferHandle m_SpriteBuffer;
		uint32_t m_SpriteCapacity = 0;
		// Per texture and filter: a set keeps its texture alive, so unused ones are pruned.
		std::unordered_map<uint64_t, CachedBindingSet> m_SpriteSets;

		std::unordered_map<AssetHandle, ResolvedSprite> m_ResolvedSprites; // this frame's lookups
		std::vector<SpriteDraw> m_SpriteDraws;
		std::vector<Interop::SpriteInstance> m_SpriteQuads;     // in extraction order
		std::vector<Interop::SpriteInstance> m_SpriteInstances; // in draw order (uploaded)
		std::vector<Batch> m_SpriteBatches;
		std::vector<SpriteQuad> m_SliceScratch;
		Renderer2DStats m_Stats;
	};

}
