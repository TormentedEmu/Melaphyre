#include "mppch.h"
#include "CameraProjection.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Math/Projection.h"
#include "Melaphyre/Scene/Components.h"

#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr float MinAxisLength = 1e-6f;
		// Perspective divides by the depth; points on the camera plane use this instead of 0.
		constexpr float MinDivisor = 1e-7f;

		// The rotation and translation of a world matrix (scale and shear removed), or nullopt.
		std::optional<glm::mat4> RigidPart(const glm::mat4& world)
		{
			const glm::vec3 xAxis(world[0]);
			const glm::vec3 zAxis(world[2]);
			const glm::vec3 position(world[3]);
			if (!Math::IsFinite(xAxis) || !Math::IsFinite(zAxis) || !Math::IsFinite(position))
				return std::nullopt;
			const float zLength = glm::length(zAxis);
			if (!(zLength > MinAxisLength))
				return std::nullopt;
			const glm::vec3 z = zAxis / zLength;
			const glm::vec3 xRejected = xAxis - glm::dot(xAxis, z) * z;
			const float xLength = glm::length(xRejected);
			if (!(xLength > MinAxisLength))
				return std::nullopt;
			const glm::vec3 x = xRejected / xLength;
			const glm::vec3 y = glm::cross(z, x);

			glm::mat4 rigid(1.0f);
			rigid[0] = glm::vec4(x, 0.0f);
			rigid[1] = glm::vec4(y, 0.0f);
			rigid[2] = glm::vec4(z, 0.0f);
			rigid[3] = glm::vec4(position, 1.0f);
			return rigid;
		}

	}

	std::optional<CameraProjection> CameraProjection::Create(const CameraComponent& camera, const glm::mat4& cameraWorld, const glm::vec2& screenSize)
	{
		const bool hasArea = screenSize.x > 0.0f && screenSize.y > 0.0f && std::isfinite(screenSize.x) && std::isfinite(screenSize.y);
		if (!hasArea)
			return std::nullopt;
		std::optional<glm::mat4> cameraToWorld = RigidPart(cameraWorld);
		if (!cameraToWorld)
			return std::nullopt;

		CameraProjection projection;
		projection.m_ScreenSize = screenSize;
		projection.m_CameraToWorld = *cameraToWorld;
		projection.m_View = glm::inverse(*cameraToWorld);
		projection.m_Orthographic = camera.Projection == ProjectionType::Orthographic;
		const float aspect = screenSize.x / screenSize.y;
		if (projection.m_Orthographic)
		{
			const float halfHeight = camera.OrthographicSize;
			const float halfWidth = halfHeight * aspect;
			projection.m_Projection = Projection::OrthographicReversedZ(-halfWidth, halfWidth, -halfHeight, halfHeight, camera.NearClip, camera.FarClip);
		}
		else
			projection.m_Projection = Projection::PerspectiveReversedZ(glm::radians(camera.FieldOfView), aspect, camera.NearClip, camera.FarClip);

		// The near plane is where reversed-Z depth is 1; read it back from the matrix, which has the
		// repaired clip planes.
		const glm::mat4& p = projection.m_Projection;
		projection.m_NearClip = projection.m_Orthographic ? (p[3][2] - 1.0f) / p[2][2] : p[3][2] / (1.0f + p[2][2]);
		return projection;
	}

	glm::vec2 CameraProjection::ToDeviceCoordinates(const glm::vec2& screenPoint) const
	{
		return glm::vec2(screenPoint.x / m_ScreenSize.x * 2.0f - 1.0f, 1.0f - screenPoint.y / m_ScreenSize.y * 2.0f);
	}

	glm::vec3 CameraProjection::ToViewPoint(const glm::vec2& device, float depth) const
	{
		const glm::mat4& p = m_Projection;
		if (m_Orthographic)
			return glm::vec3((device.x - p[3][0]) / p[0][0], (device.y - p[3][1]) / p[1][1], -depth);
		// Symmetric frustum: clip x = p00 * x, clip w = -z = depth.
		return glm::vec3(device.x * depth / p[0][0], device.y * depth / p[1][1], -depth);
	}

	WorldRay CameraProjection::ScreenToWorldRay(const glm::vec2& screenPoint) const
	{
		const glm::vec3 nearPoint = ToViewPoint(ToDeviceCoordinates(screenPoint), m_NearClip);
		const glm::vec3 viewDirection = m_Orthographic ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::normalize(nearPoint);

		WorldRay ray;
		ray.Origin = glm::vec3(m_CameraToWorld * glm::vec4(nearPoint, 1.0f));
		ray.Direction = glm::normalize(glm::vec3(m_CameraToWorld * glm::vec4(viewDirection, 0.0f)));
		return ray;
	}

	glm::vec3 CameraProjection::WorldToScreenPoint(const glm::vec3& worldPoint) const
	{
		const glm::vec4 viewPoint = m_View * glm::vec4(worldPoint, 1.0f);
		const glm::vec4 clip = m_Projection * viewPoint;
		float divisor = clip.w;
		if (!m_Orthographic && std::abs(divisor) < MinDivisor)
			divisor = std::copysign(MinDivisor, divisor);
		const glm::vec2 device = glm::vec2(clip) / divisor;
		const float x = (device.x + 1.0f) * 0.5f * m_ScreenSize.x;
		const float y = (1.0f - device.y) * 0.5f * m_ScreenSize.y;
		return glm::vec3(x, y, -viewPoint.z);
	}

	glm::vec3 CameraProjection::ScreenToWorldPoint(const glm::vec3& screenPoint) const
	{
		const glm::vec3 viewPoint = ToViewPoint(ToDeviceCoordinates(glm::vec2(screenPoint)), screenPoint.z);
		return glm::vec3(m_CameraToWorld * glm::vec4(viewPoint, 1.0f));
	}

}
