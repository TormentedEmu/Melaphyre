#include "SceneViewPanel.h"

#include "Editor/EditorContext.h"
#include "Panels/Models/AssetDropModel.h"
#include "Panels/Models/HierarchyModel.h"
#include "Panels/Models/HoverPick.h"
#include "UI/DragDropPayloads.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>
#include <imgui_internal.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>
#include <span>

namespace Melaphyre {

	namespace {

		// Drops further than this beyond the pivot's depth (a ground plane near the horizon) land at the
		// pivot's depth instead.
		constexpr float MaxPlacementDistance = 1000.0f;
		// The last resort when even the pivot plane is behind the ray.
		constexpr float FallbackPlacementDistance = 10.0f;

		Json Vector(const glm::vec3& value)
		{
			return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) });
		}

		std::string IdText(UUID id)
		{
			return std::to_string(static_cast<uint64_t>(id));
		}

		// The Scene view's ID scope in ImGuizmo.
		constexpr const char* GizmoID = "SceneGizmo";

		// Ends ImGuizmo's own drag of the Scene view's gizmo (Enable(false) inside its ID scope cancels
		// it); the next Manipulate enables it again.
		void CancelImGuizmoDrag()
		{
			ImGuizmo::PushID(GizmoID);
			ImGuizmo::Enable(false);
			ImGuizmo::PopID();
		}

		ImGuizmo::OPERATION ToOperation(GizmoTool tool)
		{
			switch (tool)
			{
				case GizmoTool::Move: return ImGuizmo::TRANSLATE;
				case GizmoTool::Rotate: return ImGuizmo::ROTATE;
				case GizmoTool::Scale: return ImGuizmo::SCALE;
				case GizmoTool::Transform: return ImGuizmo::UNIVERSAL;
				case GizmoTool::Hand: return ImGuizmo::TRANSLATE;
			}
			return ImGuizmo::TRANSLATE;
		}

		bool IsRotateHandle(ImGuizmo::MOVETYPE handle)
		{
			return handle >= ImGuizmo::MT_ROTATE_X && handle <= ImGuizmo::MT_ROTATE_SCREEN;
		}

		bool IsScaleHandle(ImGuizmo::MOVETYPE handle)
		{
			return handle >= ImGuizmo::MT_SCALE_X && handle <= ImGuizmo::MT_SCALE_XYZ;
		}

		bool NeedsEntity(std::span<const UUID> assets)
		{
			return std::any_of(assets.begin(), assets.end(), [](UUID asset) { return AssetDropModel::NeedsEntity(AssetManager::GetAssetType(asset)); });
		}

		// The snap increments ImGuizmo gets. It takes one array for all of the universal tool's handles,
		// so those follow the handle being dragged (or hovered, on the frame a drag starts).
		std::array<float, 3> SnapValues(const EditorState& state, ImGuizmo::MOVETYPE handle)
		{
			GizmoTool tool = state.Tool;
			if (tool == GizmoTool::Transform)
			{
				if (IsRotateHandle(handle))
					tool = GizmoTool::Rotate;
				else if (IsScaleHandle(handle))
					tool = GizmoTool::Scale;
				else
					tool = GizmoTool::Move;
			}
			switch (tool)
			{
				case GizmoTool::Rotate: return { state.SnapRotate, state.SnapRotate, state.SnapRotate };
				case GizmoTool::Scale: return { state.SnapScale, state.SnapScale, state.SnapScale };
				case GizmoTool::Hand:
				case GizmoTool::Move:
				case GizmoTool::Transform: break;
			}
			return { state.SnapMove.x, state.SnapMove.y, state.SnapMove.z };
		}

		const char* ShadingLabel(SceneShading shading)
		{
			switch (shading)
			{
				case SceneShading::Lit: return "Lit";
				case SceneShading::Unlit: return "Unlit";
				case SceneShading::LitWireframe: return "Lit Wireframe";
				case SceneShading::Normals: return "Normals";
				case SceneShading::AmbientOcclusion: return "Ambient Occlusion";
				case SceneShading::Roughness: return "Roughness";
				case SceneShading::Metallic: return "Metallic";
				case SceneShading::Cascades: return "Shadow Cascades";
				case SceneShading::LODLevels: return "LOD Levels";
			}
			return "Lit";
		}

		void ApplyGizmoStyle(float scale)
		{
			ImGuizmo::Style& style = ImGuizmo::GetStyle();
			style.Colors[ImGuizmo::DIRECTION_X] = Theme::AxisX;
			style.Colors[ImGuizmo::DIRECTION_Y] = Theme::AxisY;
			style.Colors[ImGuizmo::DIRECTION_Z] = Theme::AxisZ;
			style.Colors[ImGuizmo::PLANE_X] = Theme::WithAlpha(Theme::AxisX, 0.38f);
			style.Colors[ImGuizmo::PLANE_Y] = Theme::WithAlpha(Theme::AxisY, 0.38f);
			style.Colors[ImGuizmo::PLANE_Z] = Theme::WithAlpha(Theme::AxisZ, 0.38f);
			style.Colors[ImGuizmo::SELECTION] = Theme::GizmoSelected;
			style.TranslationLineThickness = 3.0f * scale;
			style.TranslationLineArrowSize = 7.0f * scale;
			style.RotationLineThickness = 2.5f * scale;
			style.RotationOuterLineThickness = 3.0f * scale;
			style.ScaleLineThickness = 3.0f * scale;
			style.ScaleLineCircleSize = 6.0f * scale;
			style.CenterCircleSize = 6.0f * scale;
		}

		// A toggle in the overlay strip.
		bool StripToggle(const char* id, const char* icon, bool& value, const char* tooltip)
		{
			const bool pressed = Widgets::IconButton(id, icon, value, tooltip);
			if (pressed)
				value = !value;
			return pressed;
		}

	}

	SceneViewPanel::SceneViewPanel(EditorUI& ui)
		: EditorPanel(ui, "Scene", "Scene", Icons::Scene), m_Editor(ui.GetEditor())
	{
	}

	SceneViewPanel::~SceneViewPanel()
	{
		// ImGuizmo's context is process-wide: a drag left in it would resume in the next Scene view.
		CancelImGuizmoDrag();
		// The viewport service outlives the panels: no preview may stay behind in it.
		EndDropHover();
	}

	std::optional<std::pair<ImVec2, ImVec2>> SceneViewPanel::GetControlRect(std::string_view control) const
	{
		const auto it = m_ControlRects.find(control);
		if (it == m_ControlRects.end())
			return std::nullopt;
		return it->second;
	}

	void SceneViewPanel::RecordControl(std::string key)
	{
		m_ControlRects[std::move(key)] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
	}

	bool SceneViewPanel::IsUnsaved() const
	{
		// The tab's unsaved marker, like the menu bar's title (the play-mode copy is never saved).
		return m_Editor.IsSceneDirty() && !m_Editor.IsPlaying();
	}

	void SceneViewPanel::OnNotDrawn()
	{
		ReleaseInteractions();
	}

	void SceneViewPanel::ReleaseInteractions()
	{
		EndDropHover();
		m_CameraCaptured = false;
		SetCursorCaptured(false);
		m_LeftPressedInView = false;
		m_Marquee = false;
		EndGizmoDrag();
	}

	void SceneViewPanel::SetCursorCaptured(bool captured)
	{
		if (captured == m_CursorCaptured)
			return;
		m_CursorCaptured = captured;
		GetUI().SetCursorCapture(EditorUI::CursorClient::SceneCamera, captured);
	}

	void SceneViewPanel::CloseGizmoSession()
	{
		GetUI().EndMergeSession(m_GizmoSession);
		m_GizmoSession.clear();
		m_GizmoTargets.clear();
		m_GizmoRoots.clear();
	}

	void SceneViewPanel::EndGizmoDrag()
	{
		if (!m_GizmoDragging)
			return;
		CloseGizmoSession();
		m_GizmoDragging = false;
		CancelImGuizmoDrag();
	}

	void SceneViewPanel::OnDraw()
	{
		m_ControlRects.clear(); // only this frame's controls
		EditorViewportService* viewports = GetUI().GetViewports();
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const ImVec2 size = ImGui::GetContentRegionAvail();
		m_ViewMin = origin;
		m_ViewMax = origin + size;
		if (size.x < 2.0f || size.y < 2.0f)
		{
			ReleaseInteractions();
			return;
		}
		if (!viewports)
		{
			ReleaseInteractions();
			Widgets::EmptyState(Icons::Warning, "The scene renderer is unavailable", "No GPU device (see the Console)");
			return;
		}

		const ImGuiIO& io = ImGui::GetIO();
		const glm::uvec2 pixels(static_cast<uint32_t>(size.x * io.DisplayFramebufferScale.x), static_cast<uint32_t>(size.y * io.DisplayFramebufferScale.y));
		EditorCamera& camera = viewports->GetCamera();
		camera.SetViewportSize(std::max(pixels.x, 1u), std::max(pixels.y, 1u));

		// Input first, so this frame's image already shows the camera move.
		const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_None) && ImGui::IsMouseHoveringRect(origin, origin + size);
		UpdateCamera(origin, hovered);

		// The view: a plain Image (no item ID) so ImGuizmo can activate over it. The overlay options live
		// in the viewport service (the strip and view.setOptions change them there).
		ViewportFrame frame;
		frame.Time = static_cast<float>(GetUI().GetTime()); // animation time: float precision is enough
		frame.DeltaTime = GetUI().GetDeltaTime();
		frame.ContentScale = ImGui::GetStyle().FontScaleDpi;
		if (nvrhi::ITexture* output = viewports->RenderSceneView(pixels, frame))
		{
			if (const ImTextureID texture = GetUI().GetHost().RegisterTexture(output))
				ImGui::Image(texture, size);
			else
				ImGui::Dummy(size);
		}
		else
		{
			ImGui::Dummy(size);
		}
		HandleAssetDrop(origin);

		if (viewports->GetSceneViewOptions().Gizmos)
			DrawTransformGizmo(origin, size);
		else
			EndGizmoDrag();
		HandleSelection(origin, size, hovered);
		DrawOrientationGizmo(origin, size);
		DrawCameraPreview(origin, size);
		DrawOverlayStrip(origin);

		// The fly-speed toast after RMB + wheel.
		if (m_FlySpeedToast > 0.0f)
		{
			m_FlySpeedToast -= GetUI().GetDeltaTime();
			const std::string text = fmt::format("Fly speed {:.2f}", camera.GetFlySpeed());
			const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
			const ImVec2 center(origin.x + size.x * 0.5f, origin.y + size.y - 48.0f);
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddRectFilled(ImVec2(center.x - textSize.x * 0.5f - 10.0f, center.y - 6.0f), ImVec2(center.x + textSize.x * 0.5f + 10.0f, center.y + textSize.y + 6.0f), Theme::ToU32(Theme::PopupBg, 0.9f), 6.0f);
			drawList->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y), Theme::ToU32(Theme::Text), text.c_str());
		}

		// No tool shortcuts while the camera is dragged: right-button + W/A/S/D/Q/E flies.
		if (!m_CameraCaptured)
			GetUI().GetShortcuts().ProcessScope(ShortcutScope::SceneView);
	}

	void SceneViewPanel::DrawOverlayStrip(const ImVec2& origin)
	{
		EditorViewportService* viewports = GetUI().GetViewports();
		// The viewport service owns the options (view.setOptions changes them too): the strip edits a copy
		// and writes it back only when it changed something.
		const SceneViewOptions current = viewports->GetSceneViewOptions();
		SceneViewOptions options = current;
		const float pad = 6.0f * ImGui::GetStyle().FontScaleDpi;
		const float height = ImGui::GetFrameHeight();
		// The combo, nine buttons and their spacing.
		const float width = 110.0f * ImGui::GetStyle().FontScaleDpi + 9.0f * (height + 2.0f) + 6.0f;
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(ImVec2(origin.x + pad - 3.0f, origin.y + pad - 3.0f), ImVec2(origin.x + pad + width, origin.y + pad + height + 3.0f), Theme::ToU32(Theme::PanelToolbarBg, 0.92f), 5.0f);
		ImGui::SetCursorScreenPos(ImVec2(origin.x + pad, origin.y + pad));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 2.0f));

		// Shading mode.
		ImGui::SetNextItemWidth(110.0f * ImGui::GetStyle().FontScaleDpi);
		if (ImGui::BeginCombo("##shading", ShadingLabel(options.Shading)))
		{
			for (const std::string& name : GetSceneShadingNames())
			{
				const SceneShading shading = *SceneShadingFromName(name);
				if (ImGui::Selectable(ShadingLabel(shading), shading == options.Shading))
					options.Shading = shading;
			}
			ImGui::EndCombo();
		}
		ImGui::SetItemTooltip("Shading mode");
		ImGui::SameLine();
		StripToggle("grid", Icons::Grid, options.Grid, "Grid");
		ImGui::SameLine();
		StripToggle("icons", Icons::Light, options.Icons, "Icons (lights, cameras, audio)");
		ImGui::SameLine();
		StripToggle("gizmos", Icons::Gizmos, options.Gizmos, "Transform and orientation gizmos");
		ImGui::SameLine();
		StripToggle("colliders", Icons::Physics, options.Colliders, "Collider outlines");
		ImGui::SameLine();
		StripToggle("navigation", Icons::Navigation, options.Navigation, "Baked navmeshes and agent paths");
		ImGui::SameLine();
		bool selectionGizmos = options.CameraFrustums && options.LightGizmos;
		if (StripToggle("selection", Icons::Camera, selectionGizmos, "Camera frustums and light ranges of the selection"))
		{
			options.CameraFrustums = selectionGizmos;
			options.LightGizmos = selectionGizmos;
		}
		ImGui::SameLine();
		StripToggle("ui", Icons::Layout, options.UI, "UI canvases at the Game view's resolution");
		ImGui::SameLine();
		StripToggle("mode2D", Icons::Sprite, options.Mode2D, "2D: look down -Z orthographically; dragging pans");
		ImGui::SameLine();
		const bool cameraSettings = Widgets::IconButton("camera", Icons::Sliders, false, "Scene camera settings");
		RecordControl("cameraSettings");
		if (cameraSettings)
			ImGui::OpenPopup("SceneCameraSettings");
		if (ImGui::BeginPopup("SceneCameraSettings"))
		{
			EditorCamera& camera = viewports->GetCamera();
			ImGui::SeparatorText("Scene Camera");
			float fov = camera.GetFieldOfView();
			// The slider spans Unity's 4 to 120 degrees; a typed angle goes to the camera, which takes 1 to 179.
			const bool fovChanged = Widgets::SliderField("Field of View", &fov, 4.0f, 120.0f, "%.0f");
			RecordControl("fieldOfView");
			if (fovChanged)
				camera.SetFieldOfView(fov);
			float speed = camera.GetFlySpeed();
			const bool speedChanged = Widgets::SliderField("Fly Speed", &speed, EditorCamera::MinFlySpeed, EditorCamera::MaxFlySpeed, "%.2f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
			RecordControl("flySpeed");
			if (speedChanged)
				camera.SetFlySpeed(speed);
			bool orthographic = camera.IsOrthographic();
			if (ImGui::Checkbox("Orthographic", &orthographic))
				camera.SetOrthographic(orthographic);
			ImGui::Checkbox("Camera Preview", &options.CameraPreview);
			ImGui::EndPopup();
		}
		ImGui::PopStyleVar();
		if (options != current)
			viewports->SetSceneViewOptions(options);
	}

	void SceneViewPanel::UpdateCamera(const ImVec2& origin, bool hovered)
	{
		EditorCamera& camera = GetUI().GetViewports()->GetCamera();
		const ImGuiIO& io = ImGui::GetIO();
		const GizmoTool tool = GetUI().GetState().Tool;

		// Drags that start in the view keep the camera until the button is released.
		const bool rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
		const bool middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
		const bool leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
		if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && (io.KeyAlt || tool == GizmoTool::Hand))))
		{
			m_CameraCaptured = true;
			// Any click focuses the view, like Unity: the fly keys must not reach the shortcuts of the
			// panel that had the focus.
			ImGui::SetWindowFocus();
		}
		if (!rightDown && !middleDown && !(leftDown && (io.KeyAlt || tool == GizmoTool::Hand)))
			m_CameraCaptured = false;

		EditorCameraInput input;
		if (m_CameraCaptured || hovered)
		{
			input.MouseDelta = glm::vec2(io.MouseDelta.x, io.MouseDelta.y) * glm::vec2(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
			if (GetUI().GetPreferences().InvertY)
				input.MouseDelta.y = -input.MouseDelta.y;
			// While the camera has the mouse the (hidden) cursor may wander off the view: the wheel still
			// sets the fly speed (EditorUI keeps it from scrolling other windows).
			if ((hovered || m_CameraCaptured) && !ImGui::IsAnyItemActive())
				input.Wheel = io.MouseWheel;
			if (GetUI().GetPreferences().ZoomToCursor)
				input.Cursor = glm::vec2(io.MousePos.x - origin.x, io.MousePos.y - origin.y) * glm::vec2(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
		}
		if (m_CameraCaptured && GetUI().GetViewports()->GetSceneViewOptions().Mode2D)
		{
			// 2D: every drag pans; the wheel zooms the orthographic view.
			input.Pan = rightDown || middleDown || leftDown;
		}
		else if (m_CameraCaptured)
		{
			input.Look = rightDown && !io.KeyAlt;
			input.Dolly = rightDown && io.KeyAlt;
			input.Orbit = leftDown && io.KeyAlt;
			input.Pan = middleDown || (leftDown && tool == GizmoTool::Hand && !io.KeyAlt);
			if (input.Look)
			{
				// RMB + WASD/QE flies (ImGui keys: the game's input is never read here).
				input.Fly.x = (ImGui::IsKeyDown(ImGuiKey_D) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_A) ? 1.0f : 0.0f);
				input.Fly.z = (ImGui::IsKeyDown(ImGuiKey_W) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_S) ? 1.0f : 0.0f);
				input.Fly.y = (ImGui::IsKeyDown(ImGuiKey_E) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_Q) ? 1.0f : 0.0f);
				input.Boost = io.KeyShift;
				if (input.Wheel != 0.0f)
					m_FlySpeedToast = 1.0f;
			}
		}
		else
		{
			input.MouseDelta = glm::vec2(0.0f);
		}
		camera.OnUpdate(GetUI().GetDeltaTime(), input);

		// Hide and free the cursor while looking around, like Unity (the editor arbitrates with the game's
		// lock; only changes are reported).
		SetCursorCaptured(m_CameraCaptured && input.Look);
	}

	void SceneViewPanel::HandleSelection(const ImVec2& origin, const ImVec2& size, bool hovered)
	{
		const ImGuiIO& io = ImGui::GetIO();
		const GizmoTool tool = GetUI().GetState().Tool;
		const glm::vec2 mouse(io.MousePos.x - origin.x, io.MousePos.y - origin.y);
		const bool additive = io.KeyShift || io.KeyCtrl;

		if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt && tool != GizmoTool::Hand && !ImGui::IsAnyItemHovered())
		{
			m_LeftPressedInView = true;
			m_PressStartedOnGizmo = ImGuizmo::IsOver() || m_GizmoDragging;
			m_PressPosition = mouse;
			m_Marquee = false;
		}
		if (!m_LeftPressedInView)
			return;
		if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			if (!m_PressStartedOnGizmo && glm::length(mouse - m_PressPosition) > io.MouseDragThreshold)
				m_Marquee = true;
			if (m_Marquee)
			{
				const ImVec2 a(origin.x + m_PressPosition.x, origin.y + m_PressPosition.y);
				const ImVec2 b = io.MousePos;
				ImDrawList* drawList = ImGui::GetWindowDrawList();
				drawList->AddRectFilled(ImMin(a, b), ImMax(a, b), Theme::ToU32(Theme::Accent, 0.18f));
				drawList->AddRect(ImMin(a, b), ImMax(a, b), Theme::ToU32(Theme::Accent, 0.9f));
			}
			return;
		}

		// Released. Only a release seen this frame counts: one that happened while the view was not drawn
		// must not pick or select.
		const bool marquee = m_Marquee;
		m_LeftPressedInView = false;
		m_Marquee = false;
		if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left) || m_PressStartedOnGizmo)
			return;
		EditorViewportService* viewports = GetUI().GetViewports();
		const glm::vec2 scale(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
		if (marquee)
		{
			Scene& scene = GetUI().GetEditor().GetActiveScene();
			const std::vector<UUID> found = viewports->FindEntitiesInRect(scene, m_PressPosition * scale, mouse * scale);
			if (additive)
				GetUI().SelectEntities(found, "add");
			else
				GetUI().SelectEntities(found);
			return;
		}
		// A click: pick through the ID target (delivered a frame or two later).
		SceneRenderer* renderer = viewports->GetSceneViewRenderer();
		if (!renderer || mouse.x < 0.0f || mouse.y < 0.0f || mouse.x >= size.x || mouse.y >= size.y)
			return;
		EditorUI* ui = &GetUI();
		const uint64_t generation = ui->GetSceneGeneration();
		auto onPicked = [ui, additive, generation](std::optional<UUID> entity) {
			if (ui->GetSceneGeneration() != generation)
				return; // the scene changed meanwhile
			if (!entity)
			{
				if (!additive)
					ui->SelectEntities({});
				return;
			}
			if (!ui->GetEditor().GetActiveScene().GetEntityByUUID(*entity))
				return;
			if (additive)
				ui->SelectEntities({ *entity }, "toggle");
			else
				ui->SelectEntities({ *entity });
			ui->PingEntity(*entity);
		};
		renderer->RequestPick(static_cast<uint32_t>(mouse.x * scale.x), static_cast<uint32_t>(mouse.y * scale.y), onPicked);
	}

	void SceneViewPanel::DrawTransformGizmo(const ImVec2& origin, const ImVec2& size)
	{
		EditorContext& editor = GetUI().GetEditor();
		EditorState& state = GetUI().GetState();
		EditorViewportService* viewports = GetUI().GetViewports();
		const EditorCamera& camera = viewports->GetCamera();
		Scene& scene = editor.GetActiveScene();
		const SelectionState& selection = editor.GetSelection().Get();
		const ImGuiIO& io = ImGui::GetIO();
		if (state.Tool == GizmoTool::Hand || selection.Kind != SelectionKind::Entities || selection.Entities.empty())
		{
			EndGizmoDrag();
			return;
		}
		const std::vector<UUID> roots = HierarchyModel::GetSelectionRoots(scene, selection.Entities);
		// The drag's start state belongs to its targets and its scene: other targets mid-drag (a selection
		// change, a destroyed entity) or another scene (Play started or stopped) end it.
		if (m_GizmoDragging && (roots != m_GizmoRoots || GetUI().GetSceneGeneration() != m_GizmoSceneGeneration))
			EndGizmoDrag();
		if (roots.empty())
			return;

		ImGuizmo::SetDrawlist();
		ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);
		ImGuizmo::SetOrthographic(camera.IsOrthographic());
		ImGuizmo::SetGizmoSizeClipSpace(0.12f * GetUI().GetPreferences().GizmoSize);
		ApplyGizmoStyle(ImGui::GetStyle().FontScaleDpi);

		if (!m_GizmoDragging)
		{
			// The frame: the active entity (Pivot) or the bounds' centre (Center), local or world axes.
			UUID active = UUID(selection.Active);
			if (std::find(roots.begin(), roots.end(), active) == roots.end())
				active = roots.back();
			const Entity activeEntity = scene.GetEntityByUUID(active);
			if (!activeEntity)
				return;
			glm::vec3 position(0.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			glm::vec3 scale(1.0f);
			const glm::mat4 activeWorld = scene.GetWorldTransform(activeEntity);
			if (!Math::DecomposeTransform(activeWorld, position, rotation, scale))
				return;
			// The object's own axes, also for mirrored scales (decomposing folds a mirror into X, which turned
			// the Local handles of a (1, -1, 1) scale around).
			if (const std::optional<glm::quat> axes = GizmoMath::GetAxesRotation(activeWorld, activeEntity.GetTransform().Scale))
				rotation = *axes;
			if (state.Pivot == PivotMode::Center)
			{
				const AABB bounds = viewports->ComputeBounds(scene, roots);
				if (bounds.IsValid())
					position = bounds.GetCenter();
			}
			// Scale handles and the universal tool use the object's own axes: ImGuizmo scales in the frame's
			// local space, and GizmoMath multiplies each target's local scale.
			const bool local = state.Space == HandleSpace::Local || state.Tool == GizmoTool::Scale || state.Tool == GizmoTool::Transform;
			m_GizmoMatrix = GizmoMath::MakeFrame(position, rotation, local);
		}

		const glm::mat4 view = camera.GetViewMatrix();
		const glm::mat4 projection = camera.GetGizmoProjection();
		const bool snapping = state.Snap != io.KeyCtrl;
		const ImGuizmo::MODE mode = state.Space == HandleSpace::Local ? ImGuizmo::LOCAL : ImGuizmo::WORLD;

		ImGuizmo::PushID(GizmoID);
		// No drag starts while the camera has the mouse, Alt is held (Alt + left button orbits) or the game
		// holds the cursor (ImGuizmo tests the mouse itself, NoMouse does not stop it).
		const bool gameCursor = GetUI().IsCursorCapturedBy(EditorUI::CursorClient::Game);
		ImGuizmo::Enable(!gameCursor && (m_GizmoDragging || (!m_CameraCaptured && !io.KeyAlt)));
		const std::array<float, 3> snap = SnapValues(state, m_GizmoDragging ? ImGuizmo::GetActiveHandleType() : ImGuizmo::GetHoveredHandleType());
		const bool wasDragging = m_GizmoDragging;
		const bool changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ToOperation(state.Tool), mode, glm::value_ptr(m_GizmoMatrix), nullptr, snapping ? snap.data() : nullptr);
		m_GizmoDragging = ImGuizmo::IsUsing();
		// Inside the ID scope: ImGuizmo reports the dragged handle only to the scope that drags it (MT_NONE
		// after PopID, which made every scale drag a move that kept the scale).
		const ImGuizmo::MOVETYPE activeHandle = ImGuizmo::GetActiveHandleType();
		ImGuizmo::PopID();

		if (m_GizmoDragging && !wasDragging)
		{
			// Capture the start state: every frame of the drag works from it (no drift).
			m_GizmoChange = IsScaleHandle(activeHandle) ? GizmoChange::Scale : GizmoChange::Rigid;
			m_GizmoSceneGeneration = GetUI().GetSceneGeneration();
			m_GizmoStart = m_GizmoMatrix;
			m_GizmoRoots = roots;
			m_GizmoTargets.clear();
			for (UUID id : roots)
			{
				const Entity entity = scene.GetEntityByUUID(id);
				if (!entity)
					continue;
				GizmoTarget target;
				target.Entity = id;
				target.StartWorld = scene.GetWorldTransform(entity);
				const UUID parent = entity.GetComponent<RelationshipComponent>().Parent;
				const Entity parentEntity = parent != 0 ? scene.GetEntityByUUID(parent) : Entity();
				target.ParentWorld = parentEntity ? scene.GetWorldTransform(parentEntity) : glm::mat4(1.0f);
				target.StartLocalScale = entity.GetTransform().Scale;
				m_GizmoTargets.push_back(target);
			}
			m_GizmoSession = GetUI().BeginMergeSession();
		}
		if (m_GizmoDragging && changed)
		{
			const std::optional<std::vector<GizmoLocalTransform>> results = GizmoMath::Apply(m_GizmoTargets, m_GizmoStart, m_GizmoMatrix, m_GizmoChange, state.Pivot == PivotMode::Center);
			if (results)
			{
				for (const GizmoLocalTransform& result : *results)
				{
					const glm::quat& q = result.Rotation;
					GetUI().Enqueue("entity.setTransform",
						Json{ { "entity", IdText(result.Entity) }, { "position", Vector(result.Translation) }, { "rotation", Json::array({ JsonUtils::Number(q.x), JsonUtils::Number(q.y), JsonUtils::Number(q.z), JsonUtils::Number(q.w) }) }, { "scale", Vector(result.Scale) } },
						m_GizmoSession);
				}
			}
		}
		if (!m_GizmoDragging && wasDragging)
			CloseGizmoSession();
	}

	void SceneViewPanel::DrawOrientationGizmo(const ImVec2& origin, const ImVec2& size)
	{
		// The 2D mode keeps its angle: there is nothing to turn to.
		const SceneViewOptions& options = GetUI().GetViewports()->GetSceneViewOptions();
		if (!options.Gizmos || options.Mode2D)
			return;
		EditorCamera& camera = GetUI().GetViewports()->GetCamera();
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float radius = 34.0f * scale;
		const ImVec2 center(origin.x + size.x - radius - 14.0f * scale, origin.y + radius + 14.0f * scale);
		ImDrawList* drawList = ImGui::GetWindowDrawList();

		// Axes in view space; draw back to front.
		const glm::mat3 view = glm::mat3(camera.GetViewMatrix());
		struct Axis
		{
			glm::vec3 Direction;
			ImVec4 Color;
			const char* Label;
			float Depth;
			ImVec2 Tip;
		};
		std::array<Axis, 6> axes = { {
			{ glm::vec3(1, 0, 0), Theme::AxisX, "X", 0.0f, {} },
			{ glm::vec3(0, 1, 0), Theme::AxisY, "Y", 0.0f, {} },
			{ glm::vec3(0, 0, 1), Theme::AxisZ, "Z", 0.0f, {} },
			{ glm::vec3(-1, 0, 0), Theme::TextDisabled, nullptr, 0.0f, {} },
			{ glm::vec3(0, -1, 0), Theme::TextDisabled, nullptr, 0.0f, {} },
			{ glm::vec3(0, 0, -1), Theme::TextDisabled, nullptr, 0.0f, {} },
		} };
		for (Axis& axis : axes)
		{
			const glm::vec3 v = view * axis.Direction;
			axis.Depth = v.z;
			axis.Tip = ImVec2(center.x + v.x * radius * 0.78f, center.y - v.y * radius * 0.78f);
		}
		std::array<Axis*, 6> order;
		for (size_t i = 0; i < axes.size(); i++)
			order[i] = &axes[i];
		std::sort(order.begin(), order.end(), [](const Axis* a, const Axis* b) { return a->Depth < b->Depth; });

		const ImGuiIO& io = ImGui::GetIO();
		const bool hoverArea = ImGui::IsWindowHovered() && ImLengthSqr(io.MousePos - center) < radius * radius * 1.4f;
		drawList->AddCircleFilled(center, radius, Theme::ToU32(Theme::AppBg, hoverArea ? 0.55f : 0.32f), 32);
		const Axis* hoveredAxis = nullptr;
		for (const Axis* axis : order)
		{
			const float tipRadius = (axis->Label ? 8.0f : 5.0f) * scale;
			const bool hoveredHere = hoverArea && ImLengthSqr(io.MousePos - axis->Tip) < tipRadius * tipRadius * 1.6f;
			if (hoveredHere)
				hoveredAxis = axis;
			if (axis->Label)
				drawList->AddLine(center, axis->Tip, Theme::ToU32(axis->Color), 2.0f * scale);
			drawList->AddCircleFilled(axis->Tip, tipRadius, Theme::ToU32(hoveredHere ? Theme::GizmoSelected : axis->Color), 16);
			if (axis->Label)
			{
				const ImVec2 textSize = ImGui::CalcTextSize(axis->Label);
				drawList->AddText(ImVec2(axis->Tip.x - textSize.x * 0.5f, axis->Tip.y - textSize.y * 0.5f), IM_COL32(20, 20, 20, 255), axis->Label);
			}
		}
		// The centre toggles the projection.
		const float centerRadius = 6.0f * scale;
		const bool centerHovered = hoverArea && !hoveredAxis && ImLengthSqr(io.MousePos - center) < centerRadius * centerRadius * 2.0f;
		drawList->AddRectFilled(ImVec2(center.x - centerRadius, center.y - centerRadius), ImVec2(center.x + centerRadius, center.y + centerRadius), Theme::ToU32(centerHovered ? Theme::GizmoSelected : Theme::Text, 0.85f), 2.0f);
		const char* projection = camera.IsOrthographic() ? "Iso" : "Persp";
		const ImVec2 labelSize = ImGui::CalcTextSize(projection);
		drawList->AddText(ImVec2(center.x - labelSize.x * 0.5f, center.y + radius + 2.0f), Theme::ToU32(Theme::TextLabel), projection);

		if (hoverArea && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			// Clicking an axis looks along it towards the pivot (the X cone shows the view from +X).
			if (hoveredAxis)
				camera.AlignTo(-hoveredAxis->Direction, true);
			else if (centerHovered)
				camera.SetOrthographic(!camera.IsOrthographic());
			m_LeftPressedInView = false;
		}
		if (hoveredAxis && hoveredAxis->Label)
			ImGui::SetTooltip("View from %s%s", hoveredAxis->Direction.x + hoveredAxis->Direction.y + hoveredAxis->Direction.z > 0.0f ? "+" : "-", hoveredAxis->Label);
	}

	void SceneViewPanel::DrawCameraPreview(const ImVec2& origin, const ImVec2& size)
	{
		if (!GetUI().GetViewports()->GetSceneViewOptions().CameraPreview)
			return;
		EditorContext& editor = GetUI().GetEditor();
		const SelectionState& selection = editor.GetSelection().Get();
		if (selection.Kind != SelectionKind::Entities || selection.Entities.size() != 1)
			return;
		const Entity entity = editor.GetActiveScene().GetEntityByUUID(selection.Entities.front());
		if (!entity || !entity.HasComponent<CameraComponent>())
			return;
		const glm::uvec2 game = editor.GetGameViewSize();
		const float aspect = static_cast<float>(game.x) / static_cast<float>(game.y);
		const float width = std::max(size.x * 0.25f, 120.0f);
		const ImVec2 previewSize(width, width / aspect);
		const ImVec2 min(origin.x + size.x - previewSize.x - 12.0f, origin.y + size.y - previewSize.y - 12.0f);
		ViewportFrame frame;
		frame.Time = static_cast<float>(GetUI().GetTime()); // animation time: float precision is enough
		frame.DeltaTime = GetUI().GetDeltaTime();
		const ImGuiIO& io = ImGui::GetIO();
		nvrhi::ITexture* texture = GetUI().GetViewports()->RenderCameraPreview(entity.GetUUID(), glm::uvec2(static_cast<uint32_t>(previewSize.x * io.DisplayFramebufferScale.x), static_cast<uint32_t>(previewSize.y * io.DisplayFramebufferScale.y)), frame);
		const ImTextureID id = texture ? GetUI().GetHost().RegisterTexture(texture) : ImTextureID(0);
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(ImVec2(min.x - 2.0f, min.y - 22.0f), ImVec2(min.x + previewSize.x + 2.0f, min.y + previewSize.y + 2.0f), Theme::ToU32(Theme::PanelToolbarBg), 4.0f);
		drawList->AddText(ImVec2(min.x + 4.0f, min.y - 19.0f), Theme::ToU32(Theme::TextLabel), fmt::format("{}  {}", Icons::Camera, entity.GetName()).c_str());
		if (id)
			drawList->AddImage(id, min, min + previewSize);
	}

	glm::vec3 SceneViewPanel::ComputePlacementPoint(const EditorCamera& camera, const glm::vec2& pixel)
	{
		const Ray ray = camera.ScreenPointToRay(pixel);
		// Reach is measured from the pivot's depth: orthographic rays start far behind the pivot (the
		// view's eye is pulled back), perspective ones at the eye.
		const std::optional<float> pivotDepth = ray.Intersect(Plane::FromPointNormal(camera.GetPivot(), -camera.GetForward()));
		const float reach = pivotDepth.value_or(0.0f) + MaxPlacementDistance;
		if (std::optional<float> hit = ray.Intersect(Plane(glm::vec3(0.0f, 1.0f, 0.0f), 0.0f)); hit && *hit < reach)
			return ray.GetPoint(*hit);
		if (pivotDepth)
			return ray.GetPoint(*pivotDepth);
		return ray.Origin + glm::normalize(ray.Direction) * FallbackPlacementDistance;
	}

	void SceneViewPanel::HandleAssetDrop(const ImVec2& origin)
	{
		bool hovering = false;
		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Assets, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
			{
				const ImGuiIO& io = ImGui::GetIO();
				const glm::vec2 pixel = glm::vec2(io.MousePos.x - origin.x, io.MousePos.y - origin.y) * glm::vec2(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
				if (std::optional<std::vector<UUID>> assets = DragDropPayloads::DecodeAssets(payload->Data, static_cast<size_t>(payload->DataSize)))
				{
					if (payload->IsDelivery())
					{
						DeliverAssetDrop(*assets, pixel);
					}
					else
					{
						HoverAssetDrop(*assets, pixel);
						hovering = true;
					}
				}
			}
			ImGui::EndDragDropTarget();
		}
		// The cursor left the view, the drag was cancelled, released elsewhere or dropped here.
		if (!hovering)
			EndDropHover();
	}

	void SceneViewPanel::HoverAssetDrop(std::span<const UUID> assets, const glm::vec2& pixel)
	{
		if (!m_HoverPick.IsActive())
			m_HoverPick.Begin();
		std::optional<ViewportPick> under;
		if (NeedsEntity(assets))
		{
			RequestDropPick(pixel);
			// Until the first pick of this hover answers (a frame or two), nothing is claimed.
			if (!m_HoverPick.IsAnswered())
				return;
			under = m_HoverPick.GetUnder();
		}
		const AssetDropPlan plan = PlanAssetDrop(assets, under, pixel);
		GetUI().SetDropFeedback(plan);
		if (!plan.CanDrop())
			ImGui::GetWindowDrawList()->AddRect(m_ViewMin, m_ViewMax, Theme::ToU32(Theme::Error), 0.0f, 2.0f);
		ShowDropPreview(plan.Preview);
	}

	uint64_t SceneViewPanel::GetDropPickVersion()
	{
		// What a hover pick depends on besides the pixel: the scene (undoable edits, state changes), the camera, the
		// view's size, the icons (they take picks; the DPI scale sizes them), the game's frame (play mode shows no
		// preview, so its picks follow the game), an animation preview's time while it stands, and Alt, which changes
		// the preview's slots and so the pick's frames. A playing animation preview does not count: the hover would
		// pick again every frame for as long as it plays (its label may lag behind the pose).
		EditorContext& editor = GetUI().GetEditor();
		EditorViewportService* viewports = GetUI().GetViewports();
		const glm::mat4 viewProjection = viewports->GetCamera().GetRenderCamera().GetViewProjection();
		uint64_t version = Hash::FNV1a64(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&viewProjection), sizeof(viewProjection)));
		const glm::uvec2 size = viewports->GetViewSize(ViewportKind::Scene);
		const SceneViewOptions& options = viewports->GetSceneViewOptions();
		version = (version ^ (static_cast<uint64_t>(size.x) << 32 | size.y)) * Hash::FNV1a64Prime;
		version = (version ^ (options.Icons ? std::bit_cast<uint32_t>(ImGui::GetStyle().FontScaleDpi) : 0u)) * Hash::FNV1a64Prime;
		version = (version ^ editor.GetUndo().GetVersion()) * Hash::FNV1a64Prime;
		version = (version ^ editor.GetStateVersion()) * Hash::FNV1a64Prime;
		if (editor.IsPlaying())
			version = (version ^ editor.GetPlayFrame()) * Hash::FNV1a64Prime;
		const std::optional<AnimationPreviewState>& animation = editor.GetAnimationPreview();
		if (animation && !animation->Playing)
			version = (version ^ std::bit_cast<uint32_t>(animation->Time)) * Hash::FNV1a64Prime;
		return version * 2 + (ImGui::GetIO().KeyAlt ? 1 : 0);
	}

	void SceneViewPanel::RequestDropPick(const glm::vec2& pixel)
	{
		const uint64_t version = GetDropPickVersion();
		SceneRenderer* renderer = GetUI().GetViewports()->GetSceneViewRenderer();
		if (!renderer || pixel.x < 0.0f || pixel.y < 0.0f || !m_HoverPick.ShouldRequest(pixel, version))
			return;
		// The answer comes with a later frame's render; a hover that ended since drops it (HoverPick).
		std::function<void(HoverPick::Answer)> answer = m_HoverPick.Request(pixel, version);
		EditorUI* ui = &GetUI();
		const uint64_t generation = ui->GetSceneGeneration();
		auto onPicked = [answer = std::move(answer), ui, generation](std::optional<PickResult> result) {
			HoverPick::Answer under;
			if (result && ui->GetSceneGeneration() == generation && ui->GetEditor().GetActiveScene().GetEntityByUUID(result->Entity))
				under = ViewportPick{ result->Entity, result->Submesh };
			answer(under);
		};
		renderer->RequestPickResult(static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y), onPicked);
	}

	void SceneViewPanel::DeliverAssetDrop(std::span<const UUID> assets, const glm::vec2& pixel)
	{
		// What the label and the preview named, when the hover's pick is of this pixel and this scene; else a
		// fresh pick of the view as it shows now, the preview included.
		std::optional<ViewportPick> under;
		if (NeedsEntity(assets))
		{
			if (m_HoverPick.IsCurrent(pixel, GetDropPickVersion()))
				under = m_HoverPick.GetUnder();
			else if (Result<std::optional<ViewportPick>> picked = GetUI().GetViewports()->PickAsShown(pixel); picked.IsOk())
				under = *picked;
		}
		// The real assignment takes over from the preview.
		EndDropHover();
		GetUI().EnqueueDrop(PlanAssetDrop(assets, under, pixel));
	}

	AssetDropPlan SceneViewPanel::PlanAssetDrop(std::span<const UUID> assets, const std::optional<ViewportPick>& under, const glm::vec2& pixel)
	{
		EditorContext& editor = GetUI().GetEditor();
		AssetManagerBase& manager = AssetManager::GetActive();
		std::vector<DropAsset> dropped;
		dropped.reserve(assets.size());
		for (UUID asset : assets)
			dropped.push_back(AssetDropModel::DescribeAsset(manager, asset));
		AssetDropTarget target;
		target.Position = ComputePlacementPoint(GetUI().GetViewports()->GetCamera(), pixel);
		if (const Entity entity = under ? editor.GetActiveScene().GetEntityByUUID(under->Entity) : Entity())
		{
			// The picked renderer takes materials, scripts and sounds; controllers and clips go to the Animator above
			// it (an imported character's root).
			target.Entity = AssetDropModel::DescribeEntity(manager, entity);
			target.AnimatorEntity = AssetDropModel::DescribeEntity(manager, AssetDropModel::FindAnimatorEntity(entity));
			target.Slot = under->Slot;
			target.SlotCount = AssetDropModel::GetSlotCount(manager, entity);
			if (under->Slot)
				target.SlotName = AssetDropModel::GetSlotName(manager, entity, *under->Slot);
		}
		AssetDropContext context;
		context.Surface = AssetDropSurface::SceneView;
		context.Alt = ImGui::GetIO().KeyAlt;
		context.Playing = editor.IsPlaying();
		context.ProjectDirectory = editor.GetProjectDirectory();
		context.CreateFolder = GetUI().GetAssetCreateFolder();
		return AssetDropModel::Plan(dropped, target, context);
	}

	void SceneViewPanel::ShowDropPreview(const std::optional<AssetDropPreview>& preview)
	{
		EditorViewportService* viewports = GetUI().GetViewports();
		// Never in play mode: the view shows the game's scene as it is.
		if (preview && viewports && !GetUI().GetEditor().IsPlaying())
		{
			viewports->SetMaterialPreview(MaterialOverride{ preview->Entity, preview->Material, preview->Slot.value_or(MaterialOverride::AllSlots) });
			m_DropPreviewShown = true;
		}
		else if (m_DropPreviewShown)
		{
			if (viewports)
				viewports->SetMaterialPreview(std::nullopt);
			m_DropPreviewShown = false;
		}
	}

	void SceneViewPanel::EndDropHover()
	{
		ShowDropPreview(std::nullopt);
		m_HoverPick.End();
	}

}
