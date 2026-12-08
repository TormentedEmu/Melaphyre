#pragma once

#include "Panels/EditorPanel.h"
#include "Viewport/GizmoMath.h"

#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	class EditorCamera;
	class EditorContext;
	class Scene;

	// The Scene view (Docs/Design/Editor.md §15): the active scene from the Unity-style editor camera with
	// the overlay strip (shading, grid, icons, colliders, gizmos, camera settings), click picking and
	// marquee selection, the ImGuizmo transform gizmo (translate/rotate/scale/universal, local/global,
	// pivot/center, snapping, multi-selection), the orientation gizmo, asset drops and the selected
	// camera's preview. Edits are commands; camera moves are view state.
	class SceneViewPanel final : public EditorPanel
	{
	public:
		explicit SceneViewPanel(EditorUI& ui);
		~SceneViewPanel() override;

		// The view's screen rectangle in the last drawn frame.
		std::pair<ImVec2, ImVec2> GetViewRect() const { return { m_ViewMin, m_ViewMax }; }
		// Screen rectangles of overlay controls as last drawn (UI tests): "cameraSettings" (the strip's button),
		// "fieldOfView" and "flySpeed" (the camera settings popup's fields, with their labels).
		std::optional<std::pair<ImVec2, ImVec2>> GetControlRect(std::string_view control) const;
		// Where an asset dropped at a view pixel (framebuffer pixels) lands: on the y = 0 plane under the
		// cursor when that is within reach, else under the cursor at the pivot's depth (§15.6).
		static glm::vec3 ComputePlacementPoint(const EditorCamera& camera, const glm::vec2& pixel);
	protected:
		void OnDraw() override;
		void OnNotDrawn() override;
		ImGuiWindowFlags GetWindowFlags() const override { return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse; }
		bool HasPadding() const override { return false; }
		bool IsUnsaved() const override;
	private:
		void DrawOverlayStrip(const ImVec2& origin);
		void UpdateCamera(const ImVec2& origin, bool hovered);
		void HandleSelection(const ImVec2& origin, const ImVec2& size, bool hovered);
		void DrawTransformGizmo(const ImVec2& origin, const ImVec2& size);
		void DrawOrientationGizmo(const ImVec2& origin, const ImVec2& size);
		void DrawCameraPreview(const ImVec2& origin, const ImVec2& size);
		void HandleAssetDrop(const ImVec2& origin);
		void RecordControl(std::string key);
		// Ends what only lasts while the view is drawn: the camera drag and its cursor capture, a pending
		// click or marquee, and a gizmo drag.
		void ReleaseInteractions();
		// The Scene camera's claim in the editor's cursor-capture arbitration.
		void SetCursorCaptured(bool captured);
		// Ends the gizmo drag in progress before its release (the targets or the scene changed, the view
		// stopped drawing): closes its merge session and cancels ImGuizmo's own drag, which would
		// otherwise resume against its old origin.
		void EndGizmoDrag();
		void CloseGizmoSession();
	private:
		const EditorContext& m_Editor;
		ImVec2 m_ViewMin = ImVec2(0.0f, 0.0f);
		ImVec2 m_ViewMax = ImVec2(0.0f, 0.0f);
		bool m_LeftPressedInView = false;
		bool m_PressStartedOnGizmo = false;
		glm::vec2 m_PressPosition = glm::vec2(0.0f);
		bool m_Marquee = false;
		bool m_CameraCaptured = false;
		bool m_CursorCaptured = false;
		float m_FlySpeedToast = 0.0f;
		std::map<std::string, std::pair<ImVec2, ImVec2>, std::less<>> m_ControlRects;
		// The gizmo drag in progress.
		bool m_GizmoDragging = false;
		GizmoChange m_GizmoChange = GizmoChange::Rigid;
		uint64_t m_GizmoSceneGeneration = 0;
		glm::mat4 m_GizmoMatrix = glm::mat4(1.0f);
		glm::mat4 m_GizmoStart = glm::mat4(1.0f);
		std::vector<UUID> m_GizmoRoots;
		std::vector<GizmoTarget> m_GizmoTargets;
		std::string m_GizmoSession;
	};

}
