#include "mppch.h"
#include "CascadedShadows.h"

#include "Melaphyre/Math/Projection.h"
#include "Melaphyre/Renderer/RenderCamera.h"

#include <glm/gtc/matrix_transform.hpp>

namespace Melaphyre::ShadowMath {

	namespace {

		// The largest light-space z (towards the light) of a world-space box.
		float MaxLightSpaceZ(const AABB& box, const glm::mat4& lightView)
		{
			float result = std::numeric_limits<float>::lowest();
			for (int i = 0; i < 8; i++)
			{
				const glm::vec3 corner((i & 1) ? box.Max.x : box.Min.x, (i & 2) ? box.Max.y : box.Min.y, (i & 4) ? box.Max.z : box.Min.z);
				result = std::max(result, (lightView * glm::vec4(corner, 1.0f)).z);
			}
			return result;
		}

	}

	float ComputeSplit(uint32_t index, uint32_t count, float nearClip, float shadowDistance, float lambda)
	{
		const float p = static_cast<float>(index) / static_cast<float>(std::max(count, 1u));
		const float nearDistance = std::max(nearClip, 1e-4f);
		const float farDistance = std::max(shadowDistance, nearDistance * 1.001f);
		const float logSplit = nearDistance * std::pow(farDistance / nearDistance, p);
		const float uniformSplit = nearDistance + (farDistance - nearDistance) * p;
		const float t = std::clamp(lambda, 0.0f, 1.0f);
		return t * logSplit + (1.0f - t) * uniformSplit;
	}

	BoundingSphere FrustumSliceSphere(const RenderCamera& camera, float sliceNear, float sliceFar)
	{
		BoundingSphere sphere;
		float centerDistance = 0.0f;
		if (camera.Orthographic)
		{
			const float halfHeight = camera.OrthographicSize;
			const float halfWidth = halfHeight * camera.AspectRatio;
			const float halfDepth = (sliceFar - sliceNear) * 0.5f;
			centerDistance = (sliceNear + sliceFar) * 0.5f;
			sphere.Radius = std::sqrt(halfWidth * halfWidth + halfHeight * halfHeight + halfDepth * halfDepth);
		}
		else
		{
			const float tanY = camera.GetTanHalfFovY();
			const float tanX = camera.GetTanHalfFovX();
			const float t2 = tanX * tanX + tanY * tanY; // squared corner offset per unit depth
			centerDistance = 0.5f * (sliceNear + sliceFar) * (1.0f + t2);
			if (centerDistance > sliceFar)
			{
				// Wide fields of view: the sphere centred on the far plane is smaller.
				centerDistance = sliceFar;
				sphere.Radius = sliceFar * std::sqrt(t2);
			}
			else
			{
				const float dz = centerDistance - sliceNear;
				sphere.Radius = std::sqrt(dz * dz + sliceNear * sliceNear * t2);
			}
		}
		// Quantised so floating-point noise never changes the radius between frames.
		sphere.Radius = std::ceil(sphere.Radius * 16.0f) / 16.0f;
		sphere.Center = camera.Position + camera.Forward * centerDistance;
		return sphere;
	}

	glm::mat4 MakeLightView(const glm::vec3& lightDirection)
	{
		const glm::vec3 direction = glm::length(lightDirection) > 1e-6f ? glm::normalize(lightDirection) : glm::vec3(0.0f, -1.0f, 0.0f);
		const glm::vec3 up = std::abs(direction.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
		return glm::lookAtRH(glm::vec3(0.0f), direction, up);
	}

	Cascade FitCascade(const BoundingSphere& sphere, const glm::vec3& lightDirection, const AABB& casters, uint32_t resolution)
	{
		const glm::mat4 lightView = MakeLightView(lightDirection);
		const float radius = std::max(sphere.Radius, 1e-3f);
		glm::vec3 center = glm::vec3(lightView * glm::vec4(sphere.Center, 1.0f));
		const float texel = 2.0f * radius / static_cast<float>(std::max(resolution, 1u));
		// Texel snapping: shadow texels stay fixed in world space while the camera moves.
		center.x = std::floor(center.x / texel) * texel;
		center.y = std::floor(center.y / texel) * texel;

		float zMax = center.z + radius;
		if (casters.IsValid())
			zMax = std::max(zMax, MaxLightSpaceZ(casters, lightView));
		zMax += 1.0f;
		const float zMin = center.z - radius;

		// View-space z in [zMin, zMax]; zMax (nearest to the light) maps to depth 1.
		const glm::mat4 projection = Projection::OrthographicReversedZ(center.x - radius, center.x + radius, center.y - radius, center.y + radius, -zMax, -zMin);
		Cascade cascade;
		cascade.ViewProjection = projection * lightView;
		cascade.TexelWorldSize = texel;
		cascade.DepthRange = zMax - zMin;
		return cascade;
	}

	CascadeSet ComputeCascades(const RenderCamera& camera, const glm::vec3& lightDirection, const AABB& casters, float shadowDistance, float lambda, uint32_t resolution)
	{
		CascadeSet set;
		const float nearClip = camera.NearClip;
		const float farDistance = std::max(std::min(shadowDistance, camera.FarClip), nearClip * 1.01f);
		// Orthographic cameras have no perspective aliasing: uniform splits.
		const float splitLambda = camera.Orthographic ? 0.0f : lambda;
		float sliceNear = nearClip;
		for (uint32_t i = 0; i < CascadeCount; i++)
		{
			const float sliceFar = ComputeSplit(i + 1, CascadeCount, nearClip, farDistance, splitLambda);
			set.Splits[i] = sliceFar;
			set.Cascades[i] = FitCascade(FrustumSliceSphere(camera, sliceNear, sliceFar), lightDirection, casters, resolution);
			sliceNear = sliceFar;
		}
		return set;
	}

	float GetLocalShadowNearPlane(float range)
	{
		return std::max(0.05f, range * 0.001f);
	}

	glm::mat4 MakeSpotShadowMatrix(const glm::vec3& position, const glm::vec3& direction, float outerConeDegrees, float range, float* outFov)
	{
		const glm::vec3 forward = glm::length(direction) > 1e-6f ? glm::normalize(direction) : glm::vec3(0.0f, 0.0f, -1.0f);
		const glm::vec3 up = std::abs(forward.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
		const float fov = glm::radians(std::clamp(2.0f * outerConeDegrees + 2.0f, 2.0f, 179.0f));
		const float farPlane = std::max(range, 0.1f);
		const float nearPlane = std::min(GetLocalShadowNearPlane(farPlane), farPlane * 0.5f);
		if (outFov)
			*outFov = fov;
		return Projection::PerspectiveReversedZ(fov, 1.0f, nearPlane, farPlane) * glm::lookAtRH(position, position + forward, up);
	}

	glm::vec3 CubeFaceDirection(uint32_t face, float s, float t)
	{
		switch (face)
		{
			case 0: return glm::vec3(1.0f, -t, -s);
			case 1: return glm::vec3(-1.0f, -t, s);
			case 2: return glm::vec3(s, 1.0f, t);
			case 3: return glm::vec3(s, -1.0f, -t);
			case 4: return glm::vec3(s, -t, 1.0f);
			default: return glm::vec3(-s, -t, -1.0f);
		}
	}

	glm::mat4 MakePointShadowFaceMatrix(const glm::vec3& position, uint32_t face, float range)
	{
		// View basis rows (right, up, back) per face: the direction of texel (s, t) is
		// right * s - up * t - back, so the rendered image matches the cube lookup (a mirror).
		static constexpr std::array<std::array<glm::vec3, 3>, 6> Bases = { {
			{ glm::vec3(0, 0, -1), glm::vec3(0, 1, 0), glm::vec3(-1, 0, 0) },
			{ glm::vec3(0, 0, 1), glm::vec3(0, 1, 0), glm::vec3(1, 0, 0) },
			{ glm::vec3(1, 0, 0), glm::vec3(0, 0, -1), glm::vec3(0, -1, 0) },
			{ glm::vec3(1, 0, 0), glm::vec3(0, 0, 1), glm::vec3(0, 1, 0) },
			{ glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, 0, -1) },
			{ glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, 0, 1) },
		} };
		const auto& basis = Bases[std::min(face, 5u)];
		glm::mat4 view(1.0f);
		for (int row = 0; row < 3; row++)
		{
			for (int column = 0; column < 3; column++)
				view[column][row] = basis[row][column];
			view[3][row] = -glm::dot(basis[row], position);
		}
		const float farPlane = std::max(range, 0.1f);
		const float nearPlane = std::min(GetLocalShadowNearPlane(farPlane), farPlane * 0.5f);
		return Projection::PerspectiveReversedZ(glm::radians(90.0f), 1.0f, nearPlane, farPlane) * view;
	}

}
