#pragma once

#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/TextLayout.h"
#include "Melaphyre/UI/UIDrawList.h"
#include "Melaphyre/UI/UILayout.h"

#include "ShaderInterop/Renderer2D.h"

#include <entt/entt.hpp>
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

	struct Renderer2DStats
	{
		uint32_t Sprites = 0;       // drawn after culling
		uint32_t SpriteQuads = 0;   // instances (a sliced sprite has up to nine)
		uint32_t SpriteBatches = 0; // draw calls
		uint32_t CulledSprites = 0;
		uint32_t Canvases = 0;
		uint32_t UIElements = 0;    // resolved elements of every canvas
		uint32_t UICommands = 0;    // images and texts drawn
		uint32_t UIQuads = 0;       // instances (glyphs included)
		uint32_t UIBatches = 0;     // draw calls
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

	// The batched 2D renderer of one SceneRenderer (Docs/Design/UI.md §9): sprites and the canvases' images
	// and texts become instanced quads in one structured buffer each per frame, drawn in order with one draw
	// call per run of quads that share a texture. Main thread only; needs Renderer::Init().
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

		// Starts a frame without sprites (a view that only draws canvases); PrepareSprites does this too.
		void BeginFrame();
		// CPU work of a frame: the scene's sprites (from the extraction) culled, sorted and batched.
		void PrepareSprites(Scene& scene, const RenderScene& renderScene, const RenderCamera& camera);
		// Writes the frame's instances; call before any render pass of the frame's command list.
		void Upload(nvrhi::ICommandList* commandList);
		// Draws the sprites into `framebuffer` (HDR colour with a depth attachment, tested, not written).
		void RenderSprites(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer);

		// CPU work for the canvases: the layout at `screenSize`, the draw list, text layout, batch order and
		// instances. `canvasToClip` maps canvas pixels to clip space (MakeScreenToClip for the screen).
		void PrepareUI(Scene& scene, const glm::uvec2& screenSize, const glm::mat4& canvasToClip);
		// Forgets the canvases of the last PrepareUI() (views that draw none).
		void ClearUI();
		// Draws the canvases into `framebuffer`: display-encoded colour, depth tested when it has a depth
		// attachment (canvases placed in the world).
		void RenderUI(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer);

		// Canvas pixels (y down) to clip space for a view of `size` pixels.
		static glm::mat4 MakeScreenToClip(const glm::uvec2& size);
		// Canvas pixels of a `size` screen to the world: centred on the origin in the XY plane, facing +Z,
		// 0.01 world units per pixel (the Scene view shows canvases there).
		static glm::mat4 MakeCanvasToWorld(const glm::uvec2& size);

		bool HasSprites() const { return !m_SpriteBatches.empty(); }
		bool HasUI() const { return !m_UIBatches.empty(); }
		const Renderer2DStats& GetStats() const { return m_Stats; }
		// The quads of the last PrepareSprites() in draw order (tests).
		std::span<const Interop::SpriteInstance> GetSpriteInstances() const { return m_SpriteInstances; }
		// The layout and the quads of the last PrepareUI() (tests, the editor).
		const UILayout& GetUILayout() const { return m_UILayout; }
		std::span<const Interop::UIQuadInstance> GetUIInstances() const { return m_UIInstances; }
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
		// A texture the canvases sample this frame; the index is the commands' batch key.
		struct UITexture
		{
			nvrhi::ITexture* Texture = nullptr;
			bool PointFilter = false;
		};
		// What a draw command needs once its batch position is known.
		struct UIPrepared
		{
			uint32_t Texture = 0;              // into m_UITextures
			const TextBlock* Block = nullptr;  // Text: the laid-out glyphs (pixels)
			glm::vec2 Origin = glm::vec2(0.0f); // Text: the block's top-left corner
			float Scale = 1.0f;                // Text: pixels per element unit
			bool Snapped = false;              // Text: glyphs are placed in canvas pixels directly
			bool Valid = false;
		};
		struct UIBatch
		{
			uint32_t Texture = 0;
			uint32_t FirstInstance = 0;
			uint32_t InstanceCount = 0;
		};
		struct CachedUIText
		{
			std::string Text;
			AssetHandle Font = 0;
			uint64_t FontVersion = 0;
			float Size = 0.0f;
			float MaxWidth = 0.0f;
			TextAlignment Alignment = TextAlignment::Left;
			bool Snap = false;
			uint64_t LastUsedFrame = 0;
			TextBlock Block;
		};

		bool CreateDeviceObjects();
		bool EnsureInstanceCapacity(nvrhi::BufferHandle& buffer, uint32_t& capacity, uint32_t required, uint32_t stride, const char* label);
		nvrhi::IBindingSet* GetSpriteBindingSet(const GpuTextureView& texture);
		const ResolvedSprite* ResolveSprite(AssetHandle handle);
		void PruneBindingSets();
		uint32_t AddUITexture(nvrhi::ITexture* texture, bool pointFilter);
		UIPrepared PrepareText(Scene& scene, UIDrawCommand& command);
		void EmitUICommand(const UIDrawCommand& command, const UIPrepared& prepared);
		nvrhi::IBindingSet* GetUIBindingSet(const UITexture& texture);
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

		nvrhi::ShaderHandle m_UIVS;
		nvrhi::ShaderHandle m_UIPS;
		nvrhi::BindingLayoutHandle m_UIBindingLayout;
		nvrhi::BufferHandle m_UIBuffer;
		uint32_t m_UICapacity = 0;
		// Per texture object and filter (a set keeps its texture alive, so the address stays unique).
		std::unordered_map<uint64_t, CachedBindingSet> m_UISets;
		UILayout m_UILayout;
		UIDrawList m_UIDrawList;
		glm::mat4 m_CanvasToClip = glm::mat4(1.0f);
		std::vector<UITexture> m_UITextures;
		std::unordered_map<uint64_t, uint32_t> m_UITextureIndex;
		std::vector<UIPrepared> m_UIPrepared;
		std::vector<uint64_t> m_UIKeys;
		std::vector<uint32_t> m_UIOrder;
		std::vector<uint32_t> m_UIDepths;
		std::vector<Interop::UIQuadInstance> m_UIInstances;
		std::vector<UIBatch> m_UIBatches;
		std::unordered_map<entt::entity, CachedUIText> m_UITextCache;
		Renderer2DStats m_Stats;
	};

}
