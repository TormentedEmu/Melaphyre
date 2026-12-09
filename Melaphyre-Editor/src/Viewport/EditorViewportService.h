#pragma once

#include "Editor/ViewportService.h"
#include "Viewport/EditorCamera.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Renderer/RenderScene.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Melaphyre {

	class EditorContext;
	class Scene;
	class SceneRenderer;
	struct SceneRendererOptions;

	// Per-frame values of an interactive render.
	struct ViewportFrame
	{
		float Time = 0.0f;
		float DeltaTime = 1.0f / 60.0f;
		float ContentScale = 1.0f; // DPI scale of icons, lines and screen text
	};

	// IViewportService on the SceneRenderer (Docs/Design/Editor.md §15, §16): one renderer per
	// interactive view (the Scene view with the editor camera and overlays, the Game view with the
	// primary camera), a camera-preview renderer, and separate renderers for captures so screenshots
	// never resize what the panels show. Used by the windowed editor's panels and, through
	// IViewportService, by view.* commands in both the windowed and the headless editor. Needs
	// Renderer::Init() (IsAvailable()). Main thread only.
	class EditorViewportService final : public IViewportService
	{
	public:
		explicit EditorViewportService(EditorContext& editor);
		~EditorViewportService() override;

		EditorViewportService(const EditorViewportService&) = delete;
		EditorViewportService& operator=(const EditorViewportService&) = delete;

		// False without a GPU renderer (every capture then fails).
		bool IsAvailable() const;

		// --- Interactive views (the GUI panels) -------------------------------------------------
		// Renders the active scene for the Scene view at `size` framebuffer pixels; null on failure.
		nvrhi::ITexture* RenderSceneView(glm::uvec2 size, const ViewportFrame& frame);
		// Renders the active scene's primary camera for the Game view; null on failure. `hasCamera`
		// reports whether a primary camera exists (the image is black without one).
		nvrhi::ITexture* RenderGameView(glm::uvec2 size, const ViewportFrame& frame, bool* hasCamera = nullptr);
		// The view of a camera entity (the Scene view's camera preview inset); null on failure.
		nvrhi::ITexture* RenderCameraPreview(UUID cameraEntity, glm::uvec2 size, const ViewportFrame& frame);
		SceneRenderer* GetSceneViewRenderer() const { return m_SceneView.get(); }
		SceneRenderer* GetGameViewRenderer() const { return m_GameView.get(); }
		// Scene renders so far (views, previews and captures): the views render only when the GUI draws
		// them or a command captures one, never for frames that play.step or play.wait run.
		uint64_t GetRenderCount() const { return m_RenderCount; }

		EditorCamera& GetCamera() { return m_Camera; }
		const EditorCamera& GetCamera() const { return m_Camera; }

		// World bounds of entities and their descendants: meshes from their asset bounds, other
		// entities as a small box around their position. Invalid when nothing exists.
		AABB ComputeBounds(const Scene& scene, std::span<const UUID> entities) const;
		// Entities whose screen-space bounds intersect a Scene view rectangle (viewport pixels,
		// top-left origin): meshes by their projected bounds, lights, cameras and audio sources by their
		// icon position. Hierarchy order; inactive entities are skipped.
		std::vector<UUID> FindEntitiesInRect(Scene& scene, const glm::vec2& min, const glm::vec2& max) const;

		// The material a drop would assign, drawn by the Scene view in place of the renderer's own (Unity's
		// material drag preview). Render-only: the scene, its saves and undo never see it, and neither do the
		// Game view, camera previews, captures, view.pick, view.getStats or play mode. The Scene view panel sets it
		// while a material hovers an object and clears it when the drag leaves, ends or drops.
		void SetMaterialPreview(std::optional<MaterialOverride> preview) { m_MaterialPreview = preview; }
		const std::optional<MaterialOverride>& GetMaterialPreview() const { return m_MaterialPreview; }

		// --- IViewportService --------------------------------------------------------------------
		Result<ViewportImage> Capture(const ViewportCaptureRequest& request) override;
		SceneCameraState GetSceneCamera() const override;
		Result<void> SetSceneCamera(const SceneCameraState& camera) override;
		Result<void> FrameEntities(std::span<const UUID> entities, bool animate) override;
		const SceneViewOptions& GetSceneViewOptions() const override { return m_SceneOptions; }
		// Turning Mode2D on remembers the camera's angle and projection and looks down -Z orthographically;
		// turning it off restores them.
		void SetSceneViewOptions(const SceneViewOptions& options) override;
		const GameViewResolution& GetGameResolution() const override { return m_GameResolution; }
		void SetGameResolution(const GameViewResolution& resolution) override;
		Result<std::optional<ViewportPick>> Pick(ViewportKind view, const glm::vec2& pixel) override;
		// The Scene view as it shows now, the material preview included (what a drop's release sees; Pick and
		// view.pick render the scene as it is).
		Result<std::optional<ViewportPick>> PickAsShown(const glm::vec2& pixel);
		Result<SceneRendererStats> RenderStats(ViewportKind view) override;
		glm::uvec2 GetViewSize(ViewportKind view) const override;
	private:
		// The scene prepared for rendering (world transforms current in edit mode).
		Scene& PrepareScene();
		SceneRendererOptions MakeSceneOptions(bool overlays, const ViewportFrame& frame) const;
		static SceneRendererOptions MakeGameOptions(const ViewportFrame& frame);
		// Selected cameras' frustums and lights' ranges (Unity draws them for the selection only).
		void AddSelectionGizmos(Scene& scene, SceneRenderer& renderer) const;
		// The canvases' screens and the selected UI elements' rects where the Scene view draws the canvases.
		void AddUIGizmos(Scene& scene, SceneRenderer& renderer) const;
		// `preview`: with the material drag preview (the interactive Scene view's frames only).
		bool RenderScene(SceneRenderer& renderer, glm::uvec2 size, bool overlays, const ViewportFrame& frame, bool preview = false);
		Result<std::optional<ViewportPick>> PickView(ViewportKind view, const glm::vec2& pixel, bool preview);
		bool RenderGame(SceneRenderer& renderer, glm::uvec2 size, const ViewportFrame& frame);
		SceneRenderer* EnsureRenderer(Scope<SceneRenderer>& renderer, const char* name);
	private:
		EditorContext& m_Editor;
		EditorCamera m_Camera;
		SceneViewOptions m_SceneOptions;
		// The 3D view's camera while the 2D mode is on.
		std::optional<SceneCameraState> m_Camera3D;
		GameViewResolution m_GameResolution;
		Scope<SceneRenderer> m_SceneView;
		Scope<SceneRenderer> m_GameView;
		Scope<SceneRenderer> m_Preview;
		Scope<SceneRenderer> m_SceneCapture;
		Scope<SceneRenderer> m_GameCapture;
		glm::uvec2 m_SceneViewSize = glm::uvec2(1280, 720);
		std::optional<MaterialOverride> m_MaterialPreview;
		ViewportFrame m_LastFrame;
		uint64_t m_RenderCount = 0;
	};

}
