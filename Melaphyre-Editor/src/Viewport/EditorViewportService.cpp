#include "EditorViewportService.h"

#include "Editor/EditorContext.h"
#include "Viewport/ColliderGizmos.h"
#include "Viewport/ParticleGizmos.h"
#include "Viewport/SkeletonGizmos.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Renderer/RenderScene.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/Renderer2D.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UILayout.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Melaphyre {

	namespace {

		constexpr glm::uvec2 DefaultViewSize = glm::uvec2(1280, 720);
		constexpr uint32_t MaxViewDimension = 8192;
		constexpr float PointEntityExtent = 0.5f; // half size of the box framing an entity without a mesh
		constexpr glm::vec4 CameraFrustumColor = glm::vec4(0.85f, 0.85f, 0.85f, 1.0f);
		constexpr glm::vec4 LightGizmoColor = glm::vec4(1.0f, 0.92f, 0.45f, 1.0f);
		constexpr glm::vec4 CanvasBoundsColor = glm::vec4(0.75f, 0.75f, 0.75f, 1.0f);
		constexpr glm::vec4 SelectedRectColor = glm::vec4(0.25f, 0.6f, 1.0f, 1.0f);

		RenderDebugView ToDebugView(SceneShading shading)
		{
			switch (shading)
			{
				case SceneShading::Unlit: return RenderDebugView::BaseColor;
				case SceneShading::Normals: return RenderDebugView::Normal;
				case SceneShading::AmbientOcclusion: return RenderDebugView::AmbientOcclusion;
				case SceneShading::Roughness: return RenderDebugView::Roughness;
				case SceneShading::Metallic: return RenderDebugView::Metallic;
				case SceneShading::Cascades: return RenderDebugView::Cascades;
				case SceneShading::LODLevels: return RenderDebugView::LODLevel;
				case SceneShading::Lit:
				case SceneShading::LitWireframe: return RenderDebugView::None;
			}
			return RenderDebugView::None;
		}

		bool IsValidSize(glm::uvec2 size)
		{
			return size.x > 0 && size.y > 0 && size.x <= MaxViewDimension && size.y <= MaxViewDimension;
		}

		void ExpandEntity(const EditorContext& editor, const Scene& scene, Entity entity, AABB& bounds, std::unordered_set<UUID>& visited)
		{
			const UUID id = entity.GetUUID();
			if (!visited.insert(id).second)
				return;
			const glm::mat4 world = editor.GetShownWorldTransform(entity);
			bool hasMesh = false;
			if (const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>(); renderer && renderer->Mesh)
			{
				if (Ref<StaticMesh> mesh = AssetManager::GetAsset<StaticMesh>(renderer->Mesh); mesh && mesh->GetBounds().IsValid())
				{
					const AABB transformed = mesh->GetBounds().Transformed(world);
					if (transformed.IsValid())
					{
						bounds.Expand(transformed);
						hasMesh = true;
					}
				}
			}
			if (!hasMesh)
			{
				const glm::vec3 position = glm::vec3(world[3]);
				if (std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z))
					bounds.Expand(AABB(position - glm::vec3(PointEntityExtent), position + glm::vec3(PointEntityExtent)));
			}
			for (UUID child : entity.GetComponent<RelationshipComponent>().Children)
			{
				if (Entity childEntity = scene.GetEntityByUUID(child))
					ExpandEntity(editor, scene, childEntity, bounds, visited);
			}
		}

	}

	EditorViewportService::EditorViewportService(EditorContext& editor)
		: m_Editor(editor)
	{
	}

	EditorViewportService::~EditorViewportService() = default;

	bool EditorViewportService::IsAvailable() const
	{
		return Renderer::IsInitialized();
	}

	SceneRenderer* EditorViewportService::EnsureRenderer(Scope<SceneRenderer>& renderer, const char* name)
	{
		if (!renderer)
		{
			if (!IsAvailable())
				return nullptr;
			SceneRendererSpecification specification;
			// Editor views keep the entity-ID target: the Game view is pickable too (view.pick).
			specification.EditorView = true;
			// The Game view's statistics are the game's (Lua's Graphics.stats).
			specification.GameView = &renderer == &m_GameView;
			specification.DebugName = name;
			renderer = CreateScope<SceneRenderer>(specification);
		}
		return renderer->IsReady() ? renderer.get() : nullptr;
	}

	Scene& EditorViewportService::PrepareScene()
	{
		Scene& scene = m_Editor.GetActiveScene();
		// Commands may have moved entities since the last frame; world transforms are a pure function
		// of the local ones, so refreshing them here never changes a running game.
		scene.UpdateWorldTransforms();
		m_Editor.ApplyAnimationPreview(scene);
		return scene;
	}

	SceneRendererOptions EditorViewportService::MakeSceneOptions(bool overlays, const ViewportFrame& frame) const
	{
		SceneRendererOptions options;
		options.ScreenText = false;
		// Canvases stand in the scene at the size the Game view lays them out at.
		options.UI = m_SceneOptions.UI ? UIRenderMode::World : UIRenderMode::None;
		options.UIScreenSize = m_Editor.GetGameViewSize();
		options.DebugLines = true;
		options.Wireframe = m_SceneOptions.Shading == SceneShading::LitWireframe;
		options.DebugView = ToDebugView(m_SceneOptions.Shading);
		options.ContentScale = frame.ContentScale;
		options.Time = frame.Time;
		options.DeltaTime = frame.DeltaTime;
		// Camera frustums and light ranges are drawn for the selection only (AddSelectionGizmos).
		options.CameraFrustums = false;
		options.LightGizmos = false;
		if (overlays)
		{
			options.Grid = m_SceneOptions.Grid;
			options.Icons = m_SceneOptions.Icons;
			options.Colliders = m_SceneOptions.Colliders;
			options.Navigation = m_SceneOptions.Navigation;
			options.SelectionOutline = true;
			options.Selection = m_Editor.GetSelection().Get().Entities;
		}
		else
		{
			options.SelectionOutline = false;
		}
		return options;
	}

	SceneRendererOptions EditorViewportService::MakeGameOptions(const ViewportFrame& frame)
	{
		SceneRendererOptions options;
		options.ScreenText = true;
		options.DebugLines = true;
		options.SelectionOutline = false;
		options.ContentScale = 1.0f; // the game sees its own pixels, not the editor's DPI
		options.Time = frame.Time;
		options.DeltaTime = frame.DeltaTime;
		return options;
	}

	void EditorViewportService::SetSceneViewOptions(const SceneViewOptions& options)
	{
		const bool entering2D = options.Mode2D && !m_SceneOptions.Mode2D;
		const bool leaving2D = !options.Mode2D && m_SceneOptions.Mode2D;
		m_SceneOptions = options;
		if (entering2D)
		{
			SceneCameraState camera = GetSceneCamera();
			m_Camera3D = camera;
			// Looking down -Z from the pivot, showing about as much as the perspective view did.
			camera.Rotation = glm::vec3(0.0f);
			camera.OrthographicSize = camera.Orthographic ? camera.OrthographicSize : std::max(camera.Distance * std::tan(glm::radians(camera.FieldOfView) * 0.5f), 0.01f);
			camera.Orthographic = true;
			camera.Position = camera.Pivot + glm::vec3(0.0f, 0.0f, camera.Distance);
			static_cast<void>(SetSceneCamera(camera));
		}
		else if (leaving2D && m_Camera3D)
		{
			// The 3D angle and projection come back around where the 2D view looks now.
			SceneCameraState camera = GetSceneCamera();
			camera.Rotation = m_Camera3D->Rotation;
			camera.Orthographic = m_Camera3D->Orthographic;
			camera.OrthographicSize = m_Camera3D->OrthographicSize;
			camera.FieldOfView = m_Camera3D->FieldOfView;
			const glm::vec3 pivot = camera.Pivot;
			static_cast<void>(SetSceneCamera(camera));
			m_Camera.SetPivot(pivot);
			m_Camera3D.reset();
		}
	}

	void EditorViewportService::AddUIGizmos(Scene& scene, SceneRenderer& renderer) const
	{
		if (!m_SceneOptions.UI)
			return;
		const glm::uvec2 screen = m_Editor.GetGameViewSize();
		UILayout layout;
		layout.Resolve(scene, screen);
		if (layout.GetCanvases().empty())
			return;
		DebugDrawList& lines = renderer.GetDebugDrawList();
		const glm::mat4 canvasToWorld = Renderer2D::MakeCanvasToWorld(screen);
		auto outline = [&](const UIAffine& transform, const UIRect& rect, const glm::vec4& color) {
			const glm::vec2 corners[] = { rect.Min, glm::vec2(rect.Max.x, rect.Min.y), rect.Max, glm::vec2(rect.Min.x, rect.Max.y) };
			glm::vec3 world[4];
			for (int i = 0; i < 4; i++)
			{
				const glm::vec2 screenPoint = transform.Apply(corners[i]);
				world[i] = glm::vec3(canvasToWorld * glm::vec4(screenPoint, 0.0f, 1.0f));
			}
			for (int i = 0; i < 4; i++)
				lines.AddLine(world[i], world[(i + 1) % 4], color, 1.5f, false);
		};
		// Every canvas's screen, then the selected elements' rects (rotated with them).
		for (const UICanvas& canvas : layout.GetCanvases())
		{
			if (const UIElement* root = layout.Find(canvas.Entity))
				outline(root->ToScreen, root->Rect, CanvasBoundsColor);
		}
		for (UUID id : m_Editor.GetSelection().Get().Entities)
		{
			const Entity entity = scene.GetEntityByUUID(id);
			const UIElement* element = entity ? layout.Find(entity.GetHandle()) : nullptr;
			if (element && element->Parent >= 0)
				outline(element->ToScreen, element->Rect, SelectedRectColor);
		}
	}

	void EditorViewportService::AddSelectionGizmos(Scene& scene, SceneRenderer& renderer) const
	{
		DebugDrawList& lines = renderer.GetDebugDrawList();
		const float aspect = static_cast<float>(m_Editor.GetGameViewSize().x) / static_cast<float>(m_Editor.GetGameViewSize().y);
		// The selection's colliders are always outlined; with the scene-wide outlines on they already are.
		if (!m_SceneOptions.Colliders)
			ColliderGizmos::AddSelection(scene, m_Editor.GetSelection().Get().Entities, lines);
		for (UUID id : m_Editor.GetSelection().Get().Entities)
		{
			Entity entity = scene.GetEntityByUUID(id);
			if (!entity || !entity.IsActiveInHierarchy())
				continue;
			SkeletonGizmos::AddBones(scene, entity, lines);
			const glm::mat4 world = m_Editor.GetShownWorldTransform(entity);
			if (const ParticleSystemComponent* particles = entity.TryGetComponent<ParticleSystemComponent>())
				ParticleGizmos::AddShape(*particles, world, lines);
			if (m_SceneOptions.CameraFrustums)
			{
				if (const CameraComponent* camera = entity.TryGetComponent<CameraComponent>())
				{
					const RenderCamera view = RenderCamera::FromComponent(*camera, world, aspect);
					lines.AddFrustum(glm::inverse(view.GetCullingProjection() * view.View), CameraFrustumColor);
				}
			}
			if (m_SceneOptions.LightGizmos)
			{
				if (const LightComponent* light = entity.TryGetComponent<LightComponent>())
				{
					const glm::vec3 position = glm::vec3(world[3]);
					const glm::vec3 direction = glm::normalize(glm::vec3(world * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f)));
					if (light->Type == LightType::Point)
						lines.AddSphere(position, light->Range, LightGizmoColor);
					else if (light->Type == LightType::Spot)
						lines.AddCone(position, direction, light->Range, glm::radians(std::clamp(light->OuterConeAngle, 0.2f, 89.0f)), LightGizmoColor);
					else
						lines.AddRay(position, direction * 2.0f, LightGizmoColor);
				}
			}
		}
	}

	bool EditorViewportService::RenderScene(SceneRenderer& renderer, glm::uvec2 size, bool overlays, const ViewportFrame& frame, bool preview)
	{
		if (!IsValidSize(size))
			return false;
		Scene& scene = PrepareScene();
		m_Camera.SetViewportSize(size.x, size.y);
		renderer.SetViewportSize(size.x, size.y);
		if (overlays)
		{
			AddSelectionGizmos(scene, renderer);
			AddUIGizmos(scene, renderer);
		}
		SceneRendererOptions options = MakeSceneOptions(overlays, frame);
		// The material drag preview: the frames the Scene view shows, never while the game plays (view.pick and
		// view.getStats render the scene as it is).
		if (preview && m_MaterialPreview && !m_Editor.IsPlaying())
			options.MaterialOverrides = std::span<const MaterialOverride>(&*m_MaterialPreview, 1);
		// Only the Scene view's own frames answer the picks it asked for: a render for a command shows the scene
		// without the preview the hover's picks are about.
		options.ServePicks = preview;
		m_RenderCount++;
		renderer.Render(scene, m_Camera.GetRenderCamera(), options);
		return renderer.GetOutputTexture() != nullptr;
	}

	bool EditorViewportService::RenderGame(SceneRenderer& renderer, glm::uvec2 size, const ViewportFrame& frame)
	{
		if (!IsValidSize(size))
			return false;
		Scene& scene = PrepareScene();
		renderer.SetViewportSize(size.x, size.y);
		m_RenderCount++;
		return renderer.Render(scene, MakeGameOptions(frame));
	}

	nvrhi::ITexture* EditorViewportService::RenderSceneView(glm::uvec2 size, const ViewportFrame& frame)
	{
		m_LastFrame = frame;
		SceneRenderer* renderer = EnsureRenderer(m_SceneView, "Editor Scene View");
		if (!renderer || !IsValidSize(size))
			return nullptr;
		m_SceneViewSize = size;
		RenderScene(*renderer, size, true, frame, true);
		return renderer->GetOutputTexture();
	}

	nvrhi::ITexture* EditorViewportService::RenderGameView(glm::uvec2 size, const ViewportFrame& frame, bool* hasCamera)
	{
		m_LastFrame = frame;
		SceneRenderer* renderer = EnsureRenderer(m_GameView, "Editor Game View");
		if (!renderer || !IsValidSize(size))
			return nullptr;
		const bool rendered = RenderGame(*renderer, size, frame);
		if (hasCamera)
			*hasCamera = rendered;
		return renderer->GetOutputTexture();
	}

	nvrhi::ITexture* EditorViewportService::RenderCameraPreview(UUID cameraEntity, glm::uvec2 size, const ViewportFrame& frame)
	{
		SceneRenderer* renderer = EnsureRenderer(m_Preview, "Editor Camera Preview");
		if (!renderer || !IsValidSize(size))
			return nullptr;
		Scene& scene = PrepareScene();
		Entity entity = scene.GetEntityByUUID(cameraEntity);
		const CameraComponent* camera = entity ? entity.TryGetComponent<CameraComponent>() : nullptr;
		if (!camera)
			return nullptr;
		renderer->SetViewportSize(size.x, size.y);
		const RenderCamera view = RenderCamera::FromComponent(*camera, scene.GetWorldTransform(entity), static_cast<float>(size.x) / static_cast<float>(size.y));
		m_RenderCount++;
		renderer->Render(scene, view, MakeGameOptions(frame));
		return renderer->GetOutputTexture();
	}

	AABB EditorViewportService::ComputeBounds(const Scene& scene, std::span<const UUID> entities) const
	{
		AABB bounds;
		std::unordered_set<UUID> visited;
		for (UUID id : entities)
		{
			if (Entity entity = scene.GetEntityByUUID(id))
				ExpandEntity(m_Editor, scene, entity, bounds, visited);
		}
		return bounds;
	}

	std::vector<UUID> EditorViewportService::FindEntitiesInRect(Scene& scene, const glm::vec2& min, const glm::vec2& max) const
	{
		const glm::vec2 low = glm::min(min, max);
		const glm::vec2 high = glm::max(min, max);
		auto overlaps = [&](const glm::vec2& a, const glm::vec2& b) { return a.x <= high.x && b.x >= low.x && a.y <= high.y && b.y >= low.y; };

		std::vector<UUID> found;
		for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
		{
			if (!entity.IsActiveInHierarchy())
				continue;
			const glm::mat4 world = m_Editor.GetShownWorldTransform(entity);
			bool hit = false;
			const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>();
			Ref<StaticMesh> mesh = renderer && renderer->Mesh ? AssetManager::GetAsset<StaticMesh>(renderer->Mesh) : nullptr;
			if (mesh && mesh->GetBounds().IsValid())
			{
				// The screen rectangle of the box's corners in front of the camera.
				const AABB& box = mesh->GetBounds();
				glm::vec2 screenMin(std::numeric_limits<float>::max());
				glm::vec2 screenMax(std::numeric_limits<float>::lowest());
				bool anyInFront = false;
				for (int corner = 0; corner < 8; corner++)
				{
					const glm::vec3 local((corner & 1) ? box.Max.x : box.Min.x, (corner & 2) ? box.Max.y : box.Min.y, (corner & 4) ? box.Max.z : box.Min.z);
					if (std::optional<glm::vec2> pixel = m_Camera.WorldToScreen(glm::vec3(world * glm::vec4(local, 1.0f))))
					{
						screenMin = glm::min(screenMin, *pixel);
						screenMax = glm::max(screenMax, *pixel);
						anyInFront = true;
					}
				}
				hit = anyInFront && overlaps(screenMin, screenMax);
			}
			else if (entity.HasComponent<LightComponent>() || entity.HasComponent<CameraComponent>() || entity.HasComponent<AudioSourceComponent>())
			{
				if (std::optional<glm::vec2> pixel = m_Camera.WorldToScreen(glm::vec3(world[3])))
					hit = overlaps(*pixel, *pixel);
			}
			if (hit)
				found.push_back(entity.GetUUID());
		}
		return found;
	}

	Result<ViewportImage> EditorViewportService::Capture(const ViewportCaptureRequest& request)
	{
		const bool sceneView = request.View == ViewportKind::Scene;
		const glm::uvec2 size = request.Width > 0 && request.Height > 0 ? glm::uvec2(request.Width, request.Height) : GetViewSize(request.View);
		if (!IsValidSize(size))
			return Error("{} x {} is not a valid image size (1 to {} pixels per side)", size.x, size.y, MaxViewDimension);
		SceneRenderer* renderer = sceneView ? EnsureRenderer(m_SceneCapture, "Editor Scene Capture") : EnsureRenderer(m_GameCapture, "Editor Game Capture");
		if (!renderer)
			return Error("the scene renderer is not available (no GPU device)");

		ViewportFrame frame = m_LastFrame;
		SceneRendererOptions options = sceneView ? MakeSceneOptions(request.Overlays, frame) : MakeGameOptions(frame);
		// A capture renderer has no exposure history: start at the auto-exposure target.
		options.ResetExposure = true;
		Scene& scene = PrepareScene();
		renderer->SetViewportSize(size.x, size.y);
		m_RenderCount++;
		if (sceneView)
		{
			// The capture may differ in size from the Scene view: use a copy of the camera with its aspect.
			EditorCamera camera = m_Camera;
			camera.FinishTransition();
			camera.SetViewportSize(size.x, size.y);
			if (request.Overlays)
			{
				AddSelectionGizmos(scene, *renderer);
				AddUIGizmos(scene, *renderer);
			}
			renderer->Render(scene, camera.GetRenderCamera(), options);
		}
		else if (!renderer->Render(scene, options))
		{
			return Error("the scene has no active primary camera (add a Camera component with Primary on, or capture the Scene view)");
		}

		std::optional<std::vector<uint8_t>> pixels = renderer->ReadPixels();
		if (!pixels)
			return Error("the GPU readback failed (see the log)");
		Result<std::vector<uint8_t>> png = SceneRenderer::EncodePNG(*pixels, size.x, size.y);
		if (png.IsError())
			return Error(png.GetError());
		ViewportImage image;
		image.Width = size.x;
		image.Height = size.y;
		image.Png = std::move(*png);
		return image;
	}

	SceneCameraState EditorViewportService::GetSceneCamera() const
	{
		SceneCameraState state;
		state.Position = m_Camera.GetPosition();
		state.Rotation = m_Camera.GetRotationEuler();
		state.Pivot = m_Camera.GetPivot();
		state.Distance = m_Camera.GetDistance();
		state.FieldOfView = m_Camera.GetFieldOfView();
		state.Orthographic = m_Camera.IsOrthographic();
		state.OrthographicSize = m_Camera.GetOrthographicSize();
		return state;
	}

	Result<void> EditorViewportService::SetSceneCamera(const SceneCameraState& camera)
	{
		auto finite = [](const glm::vec3& value) { return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z); };
		if (!finite(camera.Position) || !finite(camera.Rotation) || !finite(camera.Pivot) || !std::isfinite(camera.Distance) || !std::isfinite(camera.FieldOfView) || !std::isfinite(camera.OrthographicSize))
			return Error("the camera has values that are not finite numbers");
		if (camera.FieldOfView < 1.0f || camera.FieldOfView > 179.0f)
			return Error("fieldOfView {} is outside [1, 179] degrees", camera.FieldOfView);

		// The state names the camera twice (position, and pivot plus distance): whichever changed wins.
		const SceneCameraState current = GetSceneCamera();
		auto near = [](const glm::vec3& a, const glm::vec3& b) { return glm::length(a - b) <= 1e-4f * std::max(1.0f, glm::length(b)); };
		const bool positionChanged = !near(camera.Position, current.Position);
		const bool pivotChanged = !near(camera.Pivot, current.Pivot);
		const bool distanceChanged = std::abs(camera.Distance - current.Distance) > 1e-5f * std::max(1.0f, current.Distance);

		m_Camera.FinishTransition();
		m_Camera.SetFieldOfView(camera.FieldOfView);
		m_Camera.SetOrthographic(camera.Orthographic);
		m_Camera.SetOrthographicSize(camera.OrthographicSize);
		m_Camera.SetRotation(camera.Rotation.x, camera.Rotation.y);
		m_Camera.SetDistance(std::max(camera.Distance, EditorCamera::MinDistance));
		if (pivotChanged && !positionChanged)
			m_Camera.SetPivot(camera.Pivot); // the eye follows (lookAt, framing)
		else if (distanceChanged && !positionChanged)
			m_Camera.SetPivot(current.Pivot); // dolly towards the pivot
		else
			m_Camera.SetPosition(camera.Position); // move or rotate in place: the pivot follows
		return {};
	}

	Result<void> EditorViewportService::FrameEntities(std::span<const UUID> entities, bool animate)
	{
		const AABB bounds = ComputeBounds(PrepareScene(), entities);
		if (!bounds.IsValid())
			return Error("none of the entities exists");
		m_Camera.Frame(bounds, animate);
		return {};
	}

	void EditorViewportService::SetGameResolution(const GameViewResolution& resolution)
	{
		m_GameResolution = resolution;
		// The Game view panel refits the size every frame; without one (headless) the size follows the
		// setting now, fitted into the player resolution.
		const glm::uvec2 size = FitGameResolution(resolution, m_Editor.GetDefaultGameViewSize());
		m_Editor.SetGameViewSize(size.x, size.y);
	}

	Result<std::optional<ViewportPick>> EditorViewportService::Pick(ViewportKind view, const glm::vec2& pixel)
	{
		return PickView(view, pixel, false);
	}

	Result<std::optional<ViewportPick>> EditorViewportService::PickAsShown(const glm::vec2& pixel)
	{
		return PickView(ViewportKind::Scene, pixel, true);
	}

	Result<std::optional<ViewportPick>> EditorViewportService::PickView(ViewportKind view, const glm::vec2& pixel, bool preview)
	{
		const glm::uvec2 size = GetViewSize(view);
		if (!(pixel.x >= 0.0f && pixel.y >= 0.0f && pixel.x < static_cast<float>(size.x) && pixel.y < static_cast<float>(size.y)))
			return Error("({}, {}) is outside the {} view ({} x {} pixels)", pixel.x, pixel.y, view == ViewportKind::Scene ? "scene" : "game", size.x, size.y);
		SceneRenderer* renderer = view == ViewportKind::Scene ? EnsureRenderer(m_SceneView, "Editor Scene View") : EnsureRenderer(m_GameView, "Editor Game View");
		if (!renderer)
			return Error("the scene renderer is not available (no GPU device)");
		// Render now, so the pick sees the current state.
		const bool rendered = view == ViewportKind::Scene ? RenderScene(*renderer, size, true, m_LastFrame, preview) : RenderGame(*renderer, size, m_LastFrame);
		if (!rendered && view == ViewportKind::Game)
			return Error("the scene has no active primary camera");
		const std::optional<PickResult> picked = renderer->PickAt(static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
		if (!picked || !m_Editor.GetActiveScene().GetEntityByUUID(picked->Entity))
			return std::optional<ViewportPick>();
		return std::optional<ViewportPick>(ViewportPick{ picked->Entity, picked->Submesh });
	}

	Result<SceneRendererStats> EditorViewportService::RenderStats(ViewportKind view)
	{
		SceneRenderer* renderer = view == ViewportKind::Scene ? EnsureRenderer(m_SceneView, "Editor Scene View") : EnsureRenderer(m_GameView, "Editor Game View");
		if (!renderer)
			return Error("the scene renderer is not available (no GPU device)");
		const glm::uvec2 size = GetViewSize(view);
		const bool rendered = view == ViewportKind::Scene ? RenderScene(*renderer, size, true, m_LastFrame) : RenderGame(*renderer, size, m_LastFrame);
		if (!rendered && view == ViewportKind::Game)
			return Error("the scene has no active primary camera");
		return renderer->GetStats();
	}

	glm::uvec2 EditorViewportService::GetViewSize(ViewportKind view) const
	{
		if (view == ViewportKind::Game)
			return m_Editor.GetGameViewSize();
		return IsValidSize(m_SceneViewSize) ? m_SceneViewSize : DefaultViewSize;
	}

}
