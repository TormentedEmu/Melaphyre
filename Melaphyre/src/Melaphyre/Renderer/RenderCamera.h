#pragma once

#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Scene/Components.h"

#include <glm/glm.hpp>

namespace Melaphyre {

	// What a SceneRenderer renders from (Docs/Design/SceneRenderer.md §10): a scene camera
	// (FromComponent) or the editor's free camera (Perspective/Orthographic from a view matrix).
	// Perspective projections are reversed-Z with an infinite far plane; FarClip bounds culling and the
	// default shadow distance.
	struct RenderCamera
	{
		glm::mat4 View = glm::mat4(1.0f);
		glm::mat4 Projection = glm::mat4(1.0f);
		glm::vec3 Position = glm::vec3(0.0f);
		glm::vec3 Forward = glm::vec3(0.0f, 0.0f, -1.0f);
		float NearClip = 0.1f;
		float FarClip = 1000.0f;
		bool Orthographic = false;
		float VerticalFov = 1.0471976f; // radians (perspective)
		float OrthographicSize = 5.0f;  // half height (orthographic)
		float AspectRatio = 1.0f;
		CameraClearMode ClearMode = CameraClearMode::Skybox;
		glm::vec4 BackgroundColor = CameraComponent().BackgroundColor; // sRGB

		// A scene camera; `world` is the entity's world matrix (scale is ignored).
		static RenderCamera FromComponent(const CameraComponent& camera, const glm::mat4& world, float aspectRatio);
		// A camera from a view matrix (the editor camera).
		static RenderCamera Perspective(const glm::mat4& view, float verticalFovRadians, float aspectRatio, float nearClip, float farClip);
		static RenderCamera MakeOrthographic(const glm::mat4& view, float halfHeight, float aspectRatio, float nearClip, float farClip);

		glm::mat4 GetViewProjection() const { return Projection * View; }
		// A finite projection (FarClip) for culling and frustum drawing.
		glm::mat4 GetCullingProjection() const;
		Frustum GetCullingFrustum() const { return Frustum::FromMatrix(GetCullingProjection() * View); }
		// ViewConstants::DepthUnpack: view depth from device depth.
		glm::vec4 GetDepthUnpack() const;
		float GetTanHalfFovY() const;
		float GetTanHalfFovX() const { return GetTanHalfFovY() * AspectRatio; }
		// Updates the projection after AspectRatio, the field of view or the clip planes changed.
		void UpdateProjection();
	};

	// The inverse of a world matrix without scale: the view matrix of a camera entity. Degenerate
	// matrices (zero scale, NaN) give the identity orientation at the matrix's translation.
	glm::mat4 MakeViewMatrix(const glm::mat4& world);

}
