#pragma once

#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Renderer/RenderCamera.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>

namespace Melaphyre {

	// What the Scene view sampled from the mouse and keyboard this frame (ImGui IO, never the game's
	// Input), so the camera maths stays testable without a window.
	struct EditorCameraInput
	{
		glm::vec2 MouseDelta = glm::vec2(0.0f); // pixels
		float Wheel = 0.0f;                     // notches, positive = away from the user
		bool Look = false;                      // RMB held: look around and fly
		bool Orbit = false;                     // Alt + LMB drag
		bool Pan = false;                       // MMB drag, or LMB with the Hand tool
		bool Dolly = false;                     // Alt + RMB drag
		glm::vec3 Fly = glm::vec3(0.0f);        // with Look: x right, y up, z forward, each in [-1, 1]
		bool Boost = false;                     // Shift: fly four times faster
		std::optional<glm::vec2> Cursor;        // viewport pixels, for zoom to cursor
	};

	// The Scene view's camera (Docs/Design/Editor.md §15.2): Unity-compatible orbit, pan, dolly, look
	// and fly controls around a pivot, framing and axis alignment with time-based transitions, and the
	// projections for the renderer (reversed Z) and for ImGuizmo (conventional, see GetGizmoProjection).
	// Angles: yaw about +Y and pitch about the camera's X axis, in degrees; yaw 0 and pitch 0 look along
	// -Z. Pure maths: no ImGui, no GPU.
	class EditorCamera
	{
	public:
		static constexpr float MinDistance = 0.01f;
		static constexpr float MaxDistance = 100000.0f;
		static constexpr float MinFlySpeed = 0.01f;
		static constexpr float MaxFlySpeed = 100.0f;
		static constexpr float TransitionSeconds = 0.25f;

		EditorCamera();

		// Advances transitions and applies one frame of input.
		void OnUpdate(float deltaTime, const EditorCameraInput& input);

		// --- Controls (also used directly by commands and tests) --------------------------------
		void Orbit(const glm::vec2& deltaPixels);
		void Look(const glm::vec2& deltaPixels);
		// Moves the pivot so the point under the cursor follows the mouse.
		void Pan(const glm::vec2& deltaPixels);
		// Wheel: the distance to the pivot shrinks by 10 % per notch (towards `cursor` when given).
		void Dolly(float notches, std::optional<glm::vec2> cursor = std::nullopt);
		void Fly(const glm::vec3& axes, float deltaTime, bool boost);
		// RMB + wheel: x1.2 per notch, clamped to [MinFlySpeed, MaxFlySpeed].
		void AdjustFlySpeed(float notches);
		// Fits a box (or a point, with a default size) into the view.
		void Frame(const AABB& bounds, bool animate = true);
		// Looks along `viewDirection` around the current pivot.
		void AlignTo(const glm::vec3& viewDirection, bool animate = true);
		void SetOrthographic(bool orthographic);
		void SetViewportSize(uint32_t width, uint32_t height);
		// Ends a transition at its target now.
		void FinishTransition();

		// --- State ------------------------------------------------------------------------------
		glm::vec3 GetPosition() const;
		glm::quat GetOrientation() const;
		glm::vec3 GetForward() const;
		glm::vec3 GetRight() const;
		glm::vec3 GetUp() const;
		// (pitch, yaw, 0) in degrees: the Euler angles of the orientation.
		glm::vec3 GetRotationEuler() const { return glm::vec3(m_Pitch, m_Yaw, 0.0f); }

		const glm::vec3& GetPivot() const { return m_Pivot; }
		void SetPivot(const glm::vec3& pivot);
		float GetDistance() const { return m_Distance; }
		void SetDistance(float distance);
		float GetYaw() const { return m_Yaw; }
		float GetPitch() const { return m_Pitch; }
		// Pitch is clamped to [-89.9, 89.9]; yaw is wrapped to (-180, 180].
		void SetRotation(float pitchDegrees, float yawDegrees);
		// Places the eye at `position` keeping the orientation and the distance (the pivot follows).
		void SetPosition(const glm::vec3& position);

		float GetFieldOfView() const { return m_FieldOfView; }
		void SetFieldOfView(float degrees);
		bool IsOrthographic() const { return m_Orthographic; }
		float GetOrthographicSize() const { return m_OrthographicSize; }
		void SetOrthographicSize(float halfHeight);
		float GetFlySpeed() const { return m_FlySpeed; }
		void SetFlySpeed(float speed);
		// Dynamic clipping: scales with the distance to the pivot.
		float GetNearClip() const;
		float GetFarClip() const;
		uint32_t GetViewportWidth() const { return m_ViewportWidth; }
		uint32_t GetViewportHeight() const { return m_ViewportHeight; }
		float GetAspectRatio() const;
		bool IsTransitioning() const { return m_Transition.Active; }

		// --- Matrices ---------------------------------------------------------------------------
		glm::mat4 GetViewMatrix() const;
		// What the SceneRenderer draws with (reversed Z, infinite far plane for perspective).
		RenderCamera GetRenderCamera() const;
		// ImGuizmo culls with clip-space z < 0.001 and unprojects NDC z = 0 and 1: it gets a conventional,
		// right-handed, zero-to-one, finite-far projection with +Y up, never the engine's reversed-Z
		// matrix (Docs/Design/Editor.md §15.4). Its x/y mapping equals the renderer's.
		glm::mat4 GetGizmoProjection() const;
		// The world-space ray through a viewport pixel (top-left origin).
		Ray ScreenPointToRay(const glm::vec2& pixel) const;
		// The viewport pixel of a world point; nullopt behind the camera.
		std::optional<glm::vec2> WorldToScreen(const glm::vec3& point) const;
	private:
		struct Transition
		{
			bool Active = false;
			float Elapsed = 0.0f;
			glm::vec3 FromPivot = glm::vec3(0.0f);
			glm::vec3 ToPivot = glm::vec3(0.0f);
			float FromDistance = 0.0f;
			float ToDistance = 0.0f;
			glm::quat FromOrientation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			glm::quat ToOrientation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			float FromOrthographicSize = 0.0f;
			float ToOrthographicSize = 0.0f;
		};

		void StartTransition(const glm::vec3& pivot, float distance, float pitch, float yaw, float orthographicSize, bool animate);
		void ApplyTransition();
		// The eye position the view matrix uses: orthographic views pull it back so nothing in front of
		// the pivot is clipped (the projection does not depend on it).
		glm::vec3 GetViewEye() const;
		// World units per pixel at the pivot's depth.
		float GetPixelSizeAtPivot() const;
	private:
		glm::vec3 m_Pivot = glm::vec3(0.0f, 0.5f, 0.0f);
		float m_Distance = 12.0f;
		float m_Yaw = 30.0f;
		float m_Pitch = -20.0f;
		float m_FieldOfView = 60.0f;
		bool m_Orthographic = false;
		float m_OrthographicSize = 5.0f;
		float m_FlySpeed = 1.0f;
		uint32_t m_ViewportWidth = 1280;
		uint32_t m_ViewportHeight = 720;
		Transition m_Transition;
	};

}
