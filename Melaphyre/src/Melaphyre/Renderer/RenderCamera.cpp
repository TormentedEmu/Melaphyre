#include "mppch.h"
#include "RenderCamera.h"

#include "Melaphyre/Math/Projection.h"

namespace Melaphyre {

	namespace {

		bool IsFinite(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		// Repairs camera values coming from scene files and scripts.
		void Sanitize(RenderCamera& camera)
		{
			if (!(camera.AspectRatio > 1e-6f) || !std::isfinite(camera.AspectRatio))
				camera.AspectRatio = 1.0f;
			if (!(camera.NearClip > 1e-5f) || !std::isfinite(camera.NearClip))
				camera.NearClip = 0.01f;
			if (!(camera.FarClip > camera.NearClip * 1.001f) || !std::isfinite(camera.FarClip))
				camera.FarClip = camera.NearClip * 1000.0f;
			if (!(camera.VerticalFov > 1e-3f && camera.VerticalFov < 3.13f))
				camera.VerticalFov = glm::radians(60.0f);
			if (!(camera.OrthographicSize > 1e-6f) || !std::isfinite(camera.OrthographicSize))
				camera.OrthographicSize = 5.0f;
		}

		void SetPose(RenderCamera& camera, const glm::mat4& view)
		{
			camera.View = view;
			const glm::mat4 inverse = glm::inverse(view);
			camera.Position = glm::vec3(inverse[3]);
			const glm::vec3 forward = -glm::vec3(inverse[2]);
			camera.Forward = glm::length(forward) > 1e-6f && IsFinite(forward) ? glm::normalize(forward) : glm::vec3(0.0f, 0.0f, -1.0f);
		}

	}

	glm::mat4 MakeViewMatrix(const glm::mat4& world)
	{
		const glm::vec3 position = glm::vec3(world[3]);
		glm::vec3 x = glm::vec3(world[0]);
		glm::vec3 y = glm::vec3(world[1]);
		const float lengthX = glm::length(x);
		const float lengthY = glm::length(y);
		glm::mat4 rigid(1.0f);
		if (lengthX > 1e-8f && lengthY > 1e-8f && IsFinite(x) && IsFinite(y))
		{
			// Gram-Schmidt keeps the basis orthonormal under shear.
			x /= lengthX;
			y = y - x * glm::dot(x, y);
			if (glm::length(y) > 1e-8f)
			{
				y = glm::normalize(y);
				const glm::vec3 z = glm::cross(x, y);
				rigid[0] = glm::vec4(x, 0.0f);
				rigid[1] = glm::vec4(y, 0.0f);
				rigid[2] = glm::vec4(z, 0.0f);
			}
		}
		rigid[3] = glm::vec4(IsFinite(position) ? position : glm::vec3(0.0f), 1.0f);
		return glm::inverse(rigid);
	}

	RenderCamera RenderCamera::FromComponent(const CameraComponent& component, const glm::mat4& world, float aspectRatio)
	{
		RenderCamera camera;
		camera.Orthographic = component.Projection == ProjectionType::Orthographic;
		camera.VerticalFov = glm::radians(component.FieldOfView);
		camera.OrthographicSize = component.OrthographicSize;
		camera.NearClip = component.NearClip;
		camera.FarClip = component.FarClip;
		camera.AspectRatio = aspectRatio;
		camera.ClearMode = component.ClearMode;
		camera.BackgroundColor = component.BackgroundColor;
		SetPose(camera, MakeViewMatrix(world));
		camera.UpdateProjection();
		return camera;
	}

	RenderCamera RenderCamera::Perspective(const glm::mat4& view, float verticalFovRadians, float aspectRatio, float nearClip, float farClip)
	{
		RenderCamera camera;
		camera.VerticalFov = verticalFovRadians;
		camera.AspectRatio = aspectRatio;
		camera.NearClip = nearClip;
		camera.FarClip = farClip;
		SetPose(camera, view);
		camera.UpdateProjection();
		return camera;
	}

	RenderCamera RenderCamera::MakeOrthographic(const glm::mat4& view, float halfHeight, float aspectRatio, float nearClip, float farClip)
	{
		RenderCamera camera;
		camera.Orthographic = true;
		camera.OrthographicSize = halfHeight;
		camera.AspectRatio = aspectRatio;
		camera.NearClip = nearClip;
		camera.FarClip = farClip;
		SetPose(camera, view);
		camera.UpdateProjection();
		return camera;
	}

	void RenderCamera::UpdateProjection()
	{
		Sanitize(*this);
		if (Orthographic)
		{
			const float halfWidth = OrthographicSize * AspectRatio;
			Projection = Projection::OrthographicReversedZ(-halfWidth, halfWidth, -OrthographicSize, OrthographicSize, NearClip, FarClip);
		}
		else
		{
			Projection = Projection::PerspectiveInfiniteReversedZ(VerticalFov, AspectRatio, NearClip);
		}
	}

	glm::mat4 RenderCamera::GetCullingProjection() const
	{
		if (Orthographic)
			return Projection;
		return Projection::PerspectiveReversedZ(VerticalFov, AspectRatio, NearClip, FarClip);
	}

	glm::vec4 RenderCamera::GetDepthUnpack() const
	{
		if (Orthographic)
			return glm::vec4(0.0f, 0.0f, NearClip, FarClip);
		return glm::vec4(1.0f / NearClip, 0.0f, NearClip, FarClip);
	}

	float RenderCamera::GetTanHalfFovY() const
	{
		return Orthographic ? 0.0f : std::tan(VerticalFov * 0.5f);
	}

}
