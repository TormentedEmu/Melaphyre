#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Renderer/InstanceBatching.h"
#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/ParticleRenderer.h"
#include "Melaphyre/Renderer/Renderer2D.h"
#include "Melaphyre/Renderer/RenderScene.h"
#include "Melaphyre/Renderer/TextLayout.h"

#include "ShaderInterop/PassConstants.h"
#include "ShaderInterop/ViewConstants.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class RendererContext;
	class Scene;
	struct RenderPassId;
	class SkinnedMeshCache;
	struct GpuEnvironment;
	struct GpuFont;

	enum class AmbientOcclusionQuality : uint8_t
	{
		Low = 0, // half resolution, 1 slice x 2 steps
		Medium,  // half resolution, 2 slices x 2 steps
		High     // full resolution, 3 slices x 3 steps
	};

	enum class DiffuseModel : uint8_t
	{
		Lambert = 0,
		Burley
	};

	// Shading debug views of the forward pass.
	enum class RenderDebugView : uint8_t
	{
		None = 0,
		BaseColor,
		Normal,
		AmbientOcclusion,
		Cascades,
		Roughness,
		Metallic,
		LODLevel // the LOD level each object shows (LODGroup), grey outside LOD groups
	};

	// Quality settings (Docs/Design/SceneRenderer.md §12.4, §13). They will move to the project settings.
	struct SceneRendererSettings
	{
		bool Shadows = true;
		float ShadowDistance = 100.0f;      // metres (at most the camera's far clip)
		float CascadeSplitLambda = 0.75f;   // 0 = uniform splits, 1 = logarithmic
		float CascadeBlendFraction = 0.1f;  // of each cascade's depth range
		float MaxShadowFilterTexels = 16.0f; // PCSS kernel limit
		AmbientOcclusionQuality AmbientOcclusion = AmbientOcclusionQuality::Medium;
		DiffuseModel Diffuse = DiffuseModel::Lambert;
		uint32_t MaxLights = 256;
	};

	struct SceneRendererSpecification
	{
		uint32_t Width = 1280;
		uint32_t Height = 720;
		// Editor views keep an entity-ID target (picking) and a selection mask (outline).
		bool EditorView = false;
		// Renders what the player sees (the runtime, the editor's Game view): its statistics become the
		// game's (Renderer::GetGameStats, Lua's Graphics.stats).
		bool GameView = false;
		std::string DebugName = "Scene Renderer";
		SceneRendererSettings Settings;
		// The largest instance buffer in bytes (0: the storage buffer range every Vulkan device supports,
		// 2^27). A frame needing more is not rendered; tests set small limits to reach that case.
		uint64_t MaxInstanceBufferBytes = 0;
	};

	// Where a Render() call draws the scene's canvases (Docs/Design/UI.md §9).
	enum class UIRenderMode : uint8_t
	{
		None = 0,
		Screen, // over the image, laid out at the viewport's size (Game view, runtime)
		World   // in the scene, centred on the origin, laid out at UIScreenSize (the editor's Scene view)
	};

	// What one Render() call draws besides the scene.
	struct SceneRendererOptions
	{
		bool ScreenText = true;   // screen-space TextRenderers (Game view, runtime); Scene views turn it off
		UIRenderMode UI = UIRenderMode::Screen;
		// The game's screen size canvases are laid out at, in the units the UI hit-tests with (0: the
		// viewport's). Screen: stretched over the viewport (a HiDPI window's back buffer has more pixels
		// than its screen coordinates); World: the canvas size in the scene.
		glm::uvec2 UIScreenSize = glm::uvec2(0);
		bool DebugLines = true;   // DebugDraw, GetDebugDrawList() and scripts' Debug.Draw* lines
		// Editor overlays.
		bool Grid = false;
		bool SelectionOutline = true;   // needs EditorView
		bool Icons = false;             // lights, cameras and audio sources (also pickable with EditorView)
		bool Colliders = false;         // collider outlines
		bool Navigation = false;        // baked navmeshes and agent paths
		bool CameraFrustums = false;
		bool LightGizmos = false;       // light ranges and cones
		bool Wireframe = false;         // needs the GPU's fillModeNonSolid
		std::span<const UUID> Selection;
		// Materials drawn in place of renderers' own in this frame only (the editor's material drag preview);
		// every pass sees them, the scene is not changed.
		std::span<const MaterialOverride> MaterialOverrides;
		// Whether this frame answers the asynchronous picks waiting for it (RequestPick, RequestPickResult, also those
		// outside the view, answered with nothing). The editor's renders of a view for a command (view.pick,
		// view.getStats) leave them to the view's own frames, which draw what the picks were asked about.
		bool ServePicks = true;
		float ContentScale = 1.0f;      // DPI scale of overlays and screen-space text
		RenderDebugView DebugView = RenderDebugView::None;
		// Time for shaders and auto-exposure adaptation.
		float Time = 0.0f;
		float DeltaTime = 1.0f / 60.0f;
		bool ResetExposure = false; // jump to the auto-exposure target (camera cuts, tests)
	};

	struct SceneRendererStats
	{
		uint64_t FrameIndex = 0;
		// Draw calls outside the shadow maps (meshes, sprites, canvases, particles, overlays) and of the shadow
		// maps.
		uint32_t DrawCalls = 0;
		uint32_t ShadowDrawCalls = 0;
		// Instanced mesh draws in every pass (shadows, depth, colour, outline, wireframe) and the instances
		// they drew: Instances is the number of mesh draw calls the frame would take without instancing.
		uint32_t Batches = 0;
		uint32_t Instances = 0;
		bool Instancing = true;       // RenderSettings::Instancing during the frame
		uint64_t Triangles = 0;       // of every mesh instance in every pass
		uint32_t Lights = 0;
		uint32_t ShadowedLights = 0; // cascaded + local
		uint32_t TextGlyphs = 0;
		uint32_t DebugLines = 0;
		RenderSceneStats Scene;
		Renderer2DStats Renderer2D; // sprites (their draw calls count in DrawCalls too)
		ParticleRendererStats Particles; // particle systems (their draw calls count in DrawCalls too)
	};

	using PickCallback = std::function<void(std::optional<UUID> entity)>;

	// What a pick found at a pixel: the entity and, where a mesh is drawn, its submesh (the renderer's
	// material slot); icons have no submesh.
	struct PickResult
	{
		UUID Entity = 0;
		std::optional<uint32_t> Submesh;
	};

	using PickResultCallback = std::function<void(std::optional<PickResult> result)>;

	// Renders a scene into an offscreen image (Docs/Design/SceneRenderer.md): one per viewport (Scene
	// view, Game view, camera previews, the runtime, headless screenshots). Forward PBR in linear HDR with
	// image-based lighting, PCSS shadows, GTAO, bloom, exposure, tonemapping and FXAA, then overlays.
	// The output is an RGBA8_UNORM texture holding display-encoded (sRGB) colour, in the ShaderResource
	// state between frames: ImGui samples it directly, the runtime blits it to the swapchain.
	//
	//   SceneRenderer renderer({ .Width = 1280, .Height = 720 });
	//   scene.UpdateWorldTransforms();
	//   renderer.Render(scene);                     // the scene's primary camera
	//   renderer.Render(scene, editorCamera);       // or an explicit camera
	//   ImGui::Image(imguiRenderer.RegisterTexture(renderer.GetOutputTexture()), size);
	//
	// Needs Renderer::Init(). Every Render() records and submits its own command list. Main thread only.
	class SceneRenderer
	{
	public:
		explicit SceneRenderer(const SceneRendererSpecification& specification = {});
		~SceneRenderer();

		SceneRenderer(const SceneRenderer&) = delete;
		SceneRenderer& operator=(const SceneRenderer&) = delete;

		// False when the renderer could not create its GPU resources (no graphics device, logged).
		bool IsReady() const { return m_Ready; }

		// The size takes effect at the next Render(); 0 disables rendering.
		void SetViewportSize(uint32_t width, uint32_t height);
		uint32_t GetWidth() const { return m_Specification.Width; }
		uint32_t GetHeight() const { return m_Specification.Height; }
		const SceneRendererSpecification& GetSpecification() const { return m_Specification; }
		void SetSettings(const SceneRendererSettings& settings);
		const SceneRendererSettings& GetSettings() const { return m_Specification.Settings; }

		// Renders from the scene's primary camera. Without one the output is cleared to black with only the
		// screen canvases on it (they need no camera; the UI takes input for them), and the result is false
		// when there are none. Uses the cached world transforms (update them first).
		bool Render(Scene& scene, const SceneRendererOptions& options = {});
		// Renders from an explicit camera (the editor camera); its aspect ratio follows the viewport.
		bool Render(Scene& scene, const RenderCamera& camera, const SceneRendererOptions& options = {});

		// The final image (null before the first Render()).
		nvrhi::ITexture* GetOutputTexture() const { return m_Output; }
		// The camera of the last Render().
		const RenderCamera& GetLastCamera() const { return m_Camera; }
		// Records a copy of the output into `framebuffer` (one colour attachment, scaled to fit; sRGB
		// targets are handled). The runtime presents with it.
		void BlitOutput(nvrhi::ICommandList* commandList, nvrhi::IFramebuffer* framebuffer);

		// Lines drawn by the next Render() only (then cleared).
		DebugDrawList& GetDebugDrawList() { return m_DebugDrawList; }

		// --- Readback ---
		// The output as tightly packed RGBA8 rows (display-encoded, alpha 255). Blocking: waits for the GPU.
		std::optional<std::vector<uint8_t>> ReadPixels();
		// Writes the output to a PNG file (atomic). Blocking.
		Result<void> SaveScreenshot(const std::filesystem::path& path);
		// Encodes RGBA8 pixels as PNG in memory.
		static Result<std::vector<uint8_t>> EncodePNG(std::span<const uint8_t> rgba, uint32_t width, uint32_t height);

		// --- Picking (EditorView) ---
		// Requests the entity at a pixel of the next Render() that serves picks (SceneRendererOptions::ServePicks);
		// the callback runs once the GPU finished
		// (a later Render() or PollPicks()), without stalling. Background or an invalid pixel: nullopt.
		// The UUID may name an entity destroyed since: check it against the scene.
		void RequestPick(uint32_t x, uint32_t y, PickCallback callback);
		// RequestPick with the submesh (material slot) drawn at the pixel.
		void RequestPickResult(uint32_t x, uint32_t y, PickResultCallback callback);
		// Delivers finished pick results (Render() calls it too).
		void PollPicks();
		// The entity at a pixel of the last Render(). Blocking (waits for the GPU).
		std::optional<UUID> PickEntity(uint32_t x, uint32_t y);
		// PickEntity with the submesh (material slot) drawn at the pixel.
		std::optional<PickResult> PickAt(uint32_t x, uint32_t y);
		uint32_t GetPendingPickCount() const;

		const SceneRendererStats& GetStats() const { return m_Stats; }
		// The particle batches and instances of the last Render() (tests); null when it could not be created.
		const ParticleRenderer* GetParticleRenderer() const { return m_Particles.get(); }
		const RenderScene& GetRenderScene() const { return m_RenderScene; }
	private:
		struct Targets;
		struct Pipelines;
		struct PickSlot
		{
			nvrhi::StagingTextureHandle Staging;
			nvrhi::EventQueryHandle Query;
			std::vector<UUID> PickTable;
			std::vector<uint32_t> PickSubmeshes;
			PickResultCallback Callback;
			bool InFlight = false;
			bool Submitted = false;
		};
		struct PendingPick
		{
			uint32_t X = 0;
			uint32_t Y = 0;
			PickResultCallback Callback;
		};
		// The pick table entry of a pick ID read from the entity-ID target (0: nothing).
		static std::optional<PickResult> ResolvePick(uint32_t pickID, std::span<const UUID> table, std::span<const uint32_t> submeshes);
		struct CachedText
		{
			std::string Text;
			AssetHandle Font = 0;
			uint64_t FontVersion = 0;
			float Size = 0.0f;
			TextAlignment Alignment = TextAlignment::Left;
			uint64_t LastUsedFrame = 0;
			TextBlock Block;
		};
		struct TextDraw
		{
			const GpuFont* Font = nullptr;
			uint32_t FirstGlyph = 0;
			uint32_t GlyphCount = 0;
			glm::mat4 World = glm::mat4(1.0f);
			bool WorldSpace = false;
			float ViewDepth = 0.0f;
		};

		bool CreateDeviceObjects();
		bool EnsureTargets();
		void CreateTargets();
		void ReleaseTargets();
		bool RenderInternal(Scene& scene, const RenderCamera& camera, const SceneRendererOptions& options);
		void ClearOutput();
		// Records clears of the output and entity-ID targets that keep them alive until the GPU ran them.
		void ClearTargets();
		// The camera-less frame: black with the screen canvases; false when there are none.
		bool RenderCanvasesOnly(Scene& scene, const SceneRendererOptions& options);

		// Per-frame CPU preparation.
		void PrepareViewConstants(const RenderCamera& camera, const SceneRendererOptions& options, const GpuEnvironment* environment);
		void PrepareText(Scene& scene, const SceneRendererOptions& options);
		static bool CompareTextDraws(const TextDraw& a, const TextDraw& b);
		void PrepareLines(Scene& scene, const SceneRendererOptions& options);
		void UpdateViewBindingSet(const GpuEnvironment* environment);
		bool EnsureBufferCapacity(nvrhi::BufferHandle& buffer, uint32_t& capacity, uint32_t required, uint32_t stride, const char* name);
		// The frame's instanced draws (Docs/Design/Instancing.md §4): instance data, the batches of every pass
		// and the shadow views; grows the instance buffers (false: they could not be created, nothing is drawn).
		bool PrepareInstances(Scene& scene, const SceneRendererOptions& options);
		void PrepareShadowViews();
		void PrepareOutline(Scene& scene, const SceneRendererOptions& options);
		// The binding sets that reference the instance buffers (view-lite, shadow, overlay mesh); the view set
		// follows in UpdateViewBindingSet.
		bool CreateInstanceBindingSets();
		nvrhi::IBindingSet* GetTextBindingSet(const GpuFont& font);

		// Passes (SceneRendererPasses.cpp, SceneRendererPost.cpp, SceneRendererOverlays.cpp).
		void UploadFrameData(const SceneRendererOptions& options);
		void ShadowPass();
		// Draws the batches of one shadow view (InstanceBatcher::BuildShadowView).
		void DrawShadowCasters(nvrhi::IFramebuffer* framebuffer, const nvrhi::Viewport& viewport, const glm::mat4& viewProjection, bool mirrored, uint32_t view);
		void PrepassPass();
		// Renderers drawn with a material override write their pick IDs with their own geometry: a blended or
		// cut-out override must not take the pick from under the cursor (the editor previews dragged materials
		// and picks the object under them from the same frames).
		void OverridePickPass();
		void IconPickPass(const SceneRendererOptions& options);
		void PickCopyPass();
		void AmbientOcclusionPass();
		void ForwardPass();
		void SkyboxPass();
		void TransparentPass();
		void DrawTransparentBatch(const DrawBatch& batch, uint32_t burley, const nvrhi::Viewport& viewport);
		void ExposurePass(const SceneRendererOptions& options);
		void BloomPass();
		void CompositePass();
		void OverlayPass(const SceneRendererOptions& options);
		// Draws a batch's instances with the bound state (push constants: DrawConstants or ShadowDrawConstants
		// with `constants`' FirstInstance set here) and counts it.
		void DrawInstances(const DrawBatch& batch);
		void DrawShadowInstances(const DrawBatch& batch, Interop::ShadowDrawConstants& constants);
		void DrawOverlayInstances(const DrawBatch& batch, Interop::OverlayDrawConstants& constants);
		void CountInstances(const DrawBatch& batch);
		void SelectionPass(const SceneRendererOptions& options);
		void GridPass(const SceneRendererOptions& options);
		void WireframePass();
		void LinePass();
		void IconPass(const SceneRendererOptions& options);
		void TextPass(bool worldSpace);
		void SubmitPicks();
	private:
		SceneRendererSpecification m_Specification;
		RendererContext* m_Context = nullptr;
		bool m_Ready = false;
		bool m_NeedsResize = true;
		bool m_TargetsFailed = false;
		uint64_t m_FrameIndex = 0;

		nvrhi::CommandListHandle m_CommandList;
		Scope<Targets> m_Targets;
		Scope<Pipelines> m_Pipelines;
		nvrhi::TextureHandle m_Output; // also in m_Targets; kept for GetOutputTexture()

		// Buffers.
		nvrhi::BufferHandle m_FrameBuffer;
		nvrhi::BufferHandle m_ViewBuffer;
		nvrhi::BufferHandle m_LightBuffer;
		nvrhi::BufferHandle m_ShadowBuffer;
		nvrhi::BufferHandle m_ExposureBuffer;
		nvrhi::BufferHandle m_HistogramBuffer;
		nvrhi::BufferHandle m_LineBuffer;
		nvrhi::BufferHandle m_GlyphBuffer;
		uint32_t m_LineCapacity = 0;
		uint32_t m_GlyphCapacity = 0;
		// Mesh instances (Interop::InstanceData) and the instance index list of the frame's batches; the
		// generation counts reallocations (binding sets that reference them are rebuilt).
		nvrhi::BufferHandle m_InstanceBuffer;
		nvrhi::BufferHandle m_InstanceIndexBuffer;
		uint32_t m_InstanceCapacity = 0;
		uint32_t m_InstanceIndexCapacity = 0;
		uint64_t m_InstanceBuffersGeneration = 0;
		bool m_InstanceLimitReported = false; // the error is logged once until a frame fits again
		bool m_ExposureInitialized = false;

		// Binding sets that do not depend on the viewport size.
		nvrhi::BindingSetHandle m_FrameSet;
		nvrhi::BindingSetHandle m_ShadowSet;
		nvrhi::BindingSetHandle m_ViewLiteSet;
		nvrhi::BindingSetHandle m_OverlayViewSet;
		nvrhi::BindingSetHandle m_GridViewSet;
		nvrhi::BindingSetHandle m_IconViewSet;
		nvrhi::BindingSetHandle m_LineSet;
		nvrhi::BindingSetHandle m_ViewSet;
		uint64_t m_ViewSetEnvironment = 0; // GpuEnvironment::Generation, 0 = none
		uint64_t m_ViewSetTargetsGeneration = 0;
		uint64_t m_ViewSetInstanceGeneration = 0;
		uint64_t m_InstanceSetsGeneration = 0; // of the view-lite, shadow and overlay sets
		struct TextBindingSet
		{
			nvrhi::BindingSetHandle Set;
			uint64_t LastUsedFrame = 0;
		};
		// Per font atlas; a set keeps its atlas alive, so unused ones are pruned (replaced fonts).
		std::unordered_map<nvrhi::ITexture*, TextBindingSet> m_TextSets;

		// Per-frame state.
		RenderScene m_RenderScene;
		InstanceBatcher m_Instances;
		// Shadow views of the frame's batches: per cascade, and per local shadow (a spot light's view, or the
		// first of a point light's six faces); NoShadowView when it draws nothing.
		static constexpr uint32_t NoShadowView = 0xFFFFFFFFu;
		std::array<uint32_t, ShadowMath::CascadeCount> m_CascadeShadowViews = {};
		std::vector<uint32_t> m_LocalShadowViews;
		std::vector<float> m_ParticleDepths;
		std::vector<uint32_t> m_OutlineSelected;
		std::vector<uint32_t> m_OutlineChildren;
		std::vector<uint32_t> m_OverridePickItems; // visible overridden items (editor views)
		RenderCamera m_Camera;
		Interop::ViewConstants m_ViewConstants = {};
		ShadowMath::CascadeSet m_Cascades;
		bool m_HasCascades = false;
		const GpuEnvironment* m_Environment = nullptr;
		PostProcessComponent m_PostProcess;
		bool m_SkyboxVisible = false;
		bool m_AOEnabled = false;

		DebugDrawList m_DebugDrawList;
		DebugDrawList m_FrameLines;
		std::vector<Interop::LineSegment> m_LineSegments;
		uint32_t m_DepthTestedLineCount = 0;

		std::unordered_map<entt::entity, CachedText> m_TextCache;
		std::vector<Interop::TextGlyph> m_Glyphs;
		std::vector<TextDraw> m_TextDraws;
		std::unordered_set<UUID> m_SelectionSet;

		std::vector<PickSlot> m_PickSlots;
		std::deque<PendingPick> m_PendingPicks;
		std::vector<PickResultCallback> m_RejectedPicks;

		// Shadow-map framebuffers (the maps belong to the RendererContext).
		std::array<nvrhi::FramebufferHandle, ShadowMath::CascadeCount> m_CascadeFramebuffers;
		nvrhi::FramebufferHandle m_SpotFramebuffer;
		std::vector<nvrhi::FramebufferHandle> m_PointFramebuffers;

		SceneRendererStats m_Stats;
		bool m_WireframeWarned = false;
		// The profiler's scopes named after DebugName: every Render() on the CPU, its command list on the GPU.
		Scope<RenderPassId> m_ProfilePass;
		// GPU skinning (Docs/Design/Animation.md §8); null when its pipeline could not be created.
		Scope<SkinnedMeshCache> m_Skinning;
		Scope<Renderer2D> m_Renderer2D; // sprites and canvases (Docs/Design/UI.md §9)
		Scope<ParticleRenderer> m_Particles; // particle systems (Docs/Design/Particles.md §6)
	};

}
