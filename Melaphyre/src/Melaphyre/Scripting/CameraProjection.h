#pragma once

#include <glm/glm.hpp>

#include <optional>

namespace Melaphyre {

	struct CameraComponent;

	// A ray in world space (Camera.ScreenToWorldRay).
	struct WorldRay
	{
		glm::vec3 Origin = glm::vec3(0.0f);
		glm::vec3 Direction = glm::vec3(0.0f, 0.0f, -1.0f); // unit length
	};

	// Conversions between screen pixels and world space for one camera and screen size, with the
	// engine's projection conventions (Math/Projection.h: right-handed view space looking down -Z,
	// reversed-Z perspective and orthographic matrices). Screen points are pixels from the top-left
	// corner of the view (like Input.mousePosition), y pointing down; depth is the distance in front
	// of the camera along its forward axis (negative behind it). The camera's position and rotation
	// come from its world matrix; scale is ignored.
	class CameraProjection
	{
	public:
		// nullopt when the screen has no area or the camera's world matrix has no usable rotation
		// (zero or non-finite scale). Invalid camera values are repaired like the projection helpers
		// do (field of view, clip planes, orthographic size).
		static std::optional<CameraProjection> Create(const CameraComponent& camera, const glm::mat4& cameraWorld, const glm::vec2& screenSize);

		// The ray from the near plane through the screen point (perspective: from the eye's
		// direction; orthographic: along the camera's forward axis).
		WorldRay ScreenToWorldRay(const glm::vec2& screenPoint) const;
		// x and y in pixels, z = depth. Points behind a perspective camera mirror through the centre
		// (as in Unity); points on the camera plane land far outside the view.
		glm::vec3 WorldToScreenPoint(const glm::vec3& worldPoint) const;
		// The world point at depth `screenPoint.z` under the pixel (x, y).
		glm::vec3 ScreenToWorldPoint(const glm::vec3& screenPoint) const;

		const glm::mat4& GetView() const { return m_View; }
		const glm::mat4& GetProjection() const { return m_Projection; }
		bool IsOrthographic() const { return m_Orthographic; }
	private:
		CameraProjection() = default;

		// Normalized device coordinates (x right, y up, both -1..1 across the view) of a pixel.
		glm::vec2 ToDeviceCoordinates(const glm::vec2& screenPoint) const;
		// The view-space point at `depth` under device coordinates `device`.
		glm::vec3 ToViewPoint(const glm::vec2& device, float depth) const;
	private:
		glm::mat4 m_View = glm::mat4(1.0f);
		glm::mat4 m_CameraToWorld = glm::mat4(1.0f); // rotation and translation only
		glm::mat4 m_Projection = glm::mat4(1.0f);
		glm::vec2 m_ScreenSize = glm::vec2(1.0f);
		float m_NearClip = 0.1f;
		bool m_Orthographic = false;
	};

}
