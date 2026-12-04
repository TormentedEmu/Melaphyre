#include "mppch.h"
#include "Projection.h"

#include <cmath>

namespace Melaphyre::Projection {

	namespace {

		// Camera values come from scene files and scripts: repair them instead of producing NaN.
		void Sanitize(float& verticalFov, float& aspectRatio, float& nearClip, float& farClip)
		{
			if (!(verticalFov > 1e-4f && verticalFov < 3.14f))
				verticalFov = glm::radians(60.0f);
			if (!(aspectRatio > 1e-6f) || !std::isfinite(aspectRatio))
				aspectRatio = 1.0f;
			if (!(nearClip > 1e-6f) || !std::isfinite(nearClip))
				nearClip = 0.01f;
			if (!(farClip > nearClip * 1.0001f) || !std::isfinite(farClip))
				farClip = nearClip * 1000.0f;
		}

	}

	glm::mat4 PerspectiveReversedZ(float verticalFov, float aspectRatio, float nearClip, float farClip)
	{
		Sanitize(verticalFov, aspectRatio, nearClip, farClip);

		const float focalLength = 1.0f / std::tan(verticalFov * 0.5f);
		glm::mat4 result(0.0f);
		result[0][0] = focalLength / aspectRatio;
		result[1][1] = focalLength;
		// depth = (n * f / (f - n) + z * n / (f - n)) / -z: 1 at z = -n, 0 at z = -f.
		result[2][2] = nearClip / (farClip - nearClip);
		result[2][3] = -1.0f;
		result[3][2] = farClip * nearClip / (farClip - nearClip);
		return result;
	}

	glm::mat4 PerspectiveInfiniteReversedZ(float verticalFov, float aspectRatio, float nearClip)
	{
		float farClip = std::numeric_limits<float>::max();
		Sanitize(verticalFov, aspectRatio, nearClip, farClip);

		const float focalLength = 1.0f / std::tan(verticalFov * 0.5f);
		glm::mat4 result(0.0f);
		result[0][0] = focalLength / aspectRatio;
		result[1][1] = focalLength;
		// depth = n / -z.
		result[2][2] = 0.0f;
		result[2][3] = -1.0f;
		result[3][2] = nearClip;
		return result;
	}

	glm::mat4 OrthographicReversedZ(float left, float right, float bottom, float top, float nearClip, float farClip)
	{
		// Degenerate extents (from scene data) fall back to a unit volume rather than dividing by zero.
		if (!(std::abs(right - left) > 1e-6f) || !std::isfinite(right - left))
		{
			left = -1.0f;
			right = 1.0f;
		}
		if (!(std::abs(top - bottom) > 1e-6f) || !std::isfinite(top - bottom))
		{
			bottom = -1.0f;
			top = 1.0f;
		}
		if (!(std::abs(farClip - nearClip) > 1e-6f) || !std::isfinite(farClip - nearClip))
			farClip = nearClip + 1.0f;

		glm::mat4 result(1.0f);
		result[0][0] = 2.0f / (right - left);
		result[1][1] = 2.0f / (top - bottom);
		// depth = (f + z) / (f - n): 1 at z = -n, 0 at z = -f.
		result[2][2] = 1.0f / (farClip - nearClip);
		result[3][0] = -(right + left) / (right - left);
		result[3][1] = -(top + bottom) / (top - bottom);
		result[3][2] = farClip / (farClip - nearClip);
		return result;
	}

}
