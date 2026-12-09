#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	struct SceneRendererStats;

	enum class ViewportKind
	{
		Game = 0, // the active scene's primary camera (edit mode too)
		Scene     // the editor camera
	};

	struct ViewportCaptureRequest
	{
		ViewportKind View = ViewportKind::Game;
		uint32_t Width = 0;  // 0: the view's current size (Game: the Game view size; Scene: the Scene view)
		uint32_t Height = 0;
		bool Overlays = true; // Scene view: grid, icons, selection outline and the other overlay toggles
	};

	struct ViewportImage
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<uint8_t> Png; // an encoded PNG file
	};

	// What is drawn at a pixel of a view: the entity and, for a mesh, the material slot (submesh) there.
	struct ViewportPick
	{
		UUID Entity = 0;
		std::optional<uint32_t> Slot;
	};

	// The Scene view's editor camera.
	struct SceneCameraState
	{
		glm::vec3 Position = glm::vec3(0.0f, 1.0f, 10.0f);
		glm::vec3 Rotation = glm::vec3(0.0f); // Euler degrees (pitch, yaw, 0)
		glm::vec3 Pivot = glm::vec3(0.0f);
		float Distance = 10.0f;
		float FieldOfView = 60.0f;
		bool Orthographic = false;
		float OrthographicSize = 5.0f;
	};

	// How the Scene view shades the scene.
	enum class SceneShading : uint8_t
	{
		Lit = 0,
		Unlit,        // base colour only
		LitWireframe, // lit with a wireframe overlay
		Normals,
		AmbientOcclusion,
		Roughness,
		Metallic,
		Cascades,     // shadow cascade colours
		LODLevels     // the LOD level each object shows (LODGroup), grey outside LOD groups
	};

	std::string_view SceneShadingName(SceneShading shading);
	std::optional<SceneShading> SceneShadingFromName(std::string_view name);
	std::vector<std::string> GetSceneShadingNames();

	// The Scene view's overlay strip (Docs/Design/Editor.md §15.1, §15.7): editor view state, never
	// undoable, also used by Scene view screenshots.
	struct SceneViewOptions
	{
		SceneShading Shading = SceneShading::Lit;
		bool Grid = true;
		bool Icons = true;          // light, camera and audio icons
		bool Colliders = false;     // collider outlines
		bool Navigation = true;     // baked navmeshes and agent paths
		bool CameraFrustums = true;
		bool LightGizmos = true;    // light ranges and cones
		bool Gizmos = true;         // the transform and orientation gizmos (GUI)
		bool CameraPreview = true;  // the selected camera's view in a corner (GUI)
		bool UI = true;             // canvases in the scene at the Game view's resolution, with their bounds
		bool Mode2D = false;        // orthographic, looking down -Z; dragging pans instead of rotating

		bool operator==(const SceneViewOptions&) const = default;
	};

	// The Game view's resolution setting (Docs/Design/Editor.md §16.1).
	enum class GameAspect : uint8_t
	{
		Free = 0, // fills the panel
		Aspect16x9,
		Aspect16x10,
		Aspect21x9,
		Aspect4x3,
		Aspect5x4,
		Aspect9x16,
		Fixed // Width x Height pixels
	};

	std::string_view GameAspectName(GameAspect aspect);
	std::optional<GameAspect> GameAspectFromName(std::string_view name);
	std::vector<std::string> GetGameAspectNames();
	// width / height of a fixed aspect; 0 for Free and Fixed.
	float GetGameAspectRatio(GameAspect aspect);

	struct GameViewResolution
	{
		GameAspect Aspect = GameAspect::Free;
		uint32_t Width = 0; // Fixed only
		uint32_t Height = 0;

		bool operator==(const GameViewResolution&) const = default;
	};

	// The largest size with the resolution's aspect that fits into an available area (the Game view
	// panel); Fixed returns its pixels, Free the whole area. Never 0 for a non-empty area.
	glm::uvec2 FitGameResolution(const GameViewResolution& resolution, glm::uvec2 available);

	// What the view.* commands need from the renderer: captures of the Game and Scene views, the
	// editor camera, the Scene view options and picking. The editor installs an implementation when a
	// GPU device exists, in the windowed and in the headless editor (EditorContext::SetViewportService);
	// without one those commands report ViewUnavailable. Called on the main thread; Capture() and
	// Pick() block until the GPU readback completes.
	class IViewportService
	{
	public:
		virtual ~IViewportService() = default;

		virtual Result<ViewportImage> Capture(const ViewportCaptureRequest& request) = 0;
		virtual SceneCameraState GetSceneCamera() const = 0;
		virtual Result<void> SetSceneCamera(const SceneCameraState& camera) = 0;
		// Fits the entities (with their children) into the Scene view (animated in the GUI).
		virtual Result<void> FrameEntities(std::span<const UUID> entities, bool animate) = 0;

		virtual const SceneViewOptions& GetSceneViewOptions() const = 0;
		virtual void SetSceneViewOptions(const SceneViewOptions& options) = 0;

		virtual const GameViewResolution& GetGameResolution() const = 0;
		virtual void SetGameResolution(const GameViewResolution& resolution) = 0;

		// The entity drawn at a pixel of a view at its current size (top-left origin) and, for a mesh, the
		// material slot (submesh) drawn there; nullopt for none.
		virtual Result<std::optional<ViewportPick>> Pick(ViewportKind view, const glm::vec2& pixel) = 0;
		// Renders a view now at its current size and returns that frame's statistics (draw calls, instanced
		// batches, triangles; Docs/Design/Instancing.md §6).
		virtual Result<SceneRendererStats> RenderStats(ViewportKind view) = 0;
		// The size the view renders at now.
		virtual glm::uvec2 GetViewSize(ViewportKind view) const = 0;
	};

}
