#include "mppch.h"
#include "Math.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Melaphyre::Math {

	glm::mat4 ComposeTransform(const glm::vec3& translation, const glm::quat& rotation, const glm::vec3& scale)
	{
		// translate * rotate * scale without the two matrix products (the same values: every product term
		// beside these is a multiplication by 0 or 1).
		glm::mat4 result = glm::mat4_cast(rotation);
		result[0] *= scale.x;
		result[1] *= scale.y;
		result[2] *= scale.z;
		result[3] = glm::vec4(translation, 1.0f);
		return result;
	}

	bool DecomposeTransform(const glm::mat4& transform, glm::vec3& translation, glm::quat& rotation, glm::vec3& scale)
	{
		if (!IsFinite(transform))
			return false;
		if (std::abs(transform[0][3]) > Epsilon || std::abs(transform[1][3]) > Epsilon || std::abs(transform[2][3]) > Epsilon || std::abs(transform[3][3] - 1.0f) > Epsilon)
			return false;

		glm::vec3 axes[3] = { glm::vec3(transform[0]), glm::vec3(transform[1]), glm::vec3(transform[2]) };
		glm::vec3 resultScale(glm::length(axes[0]), glm::length(axes[1]), glm::length(axes[2]));
		if (resultScale.x < Epsilon || resultScale.y < Epsilon || resultScale.z < Epsilon)
			return false;

		for (int i = 0; i < 3; i++)
			axes[i] /= resultScale[i];

		// A mirrored basis cannot be a rotation: move the reflection into the X scale.
		if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 0.0f)
		{
			resultScale.x = -resultScale.x;
			axes[0] = -axes[0];
		}

		// Collinear or coplanar axes (zero volume) have no rotation.
		if (std::abs(glm::dot(glm::cross(axes[0], axes[1]), axes[2])) < 1e-4f)
			return false;

		// Remove shear and numerical drift: Gram-Schmidt keeps the result a proper rotation.
		const glm::vec3 orthogonalY = axes[1] - glm::dot(axes[1], axes[0]) * axes[0];
		if (glm::length(orthogonalY) < Epsilon)
			return false;
		axes[1] = glm::normalize(orthogonalY);
		axes[2] = glm::cross(axes[0], axes[1]);

		translation = glm::vec3(transform[3]);
		rotation = glm::normalize(glm::quat_cast(glm::mat3(axes[0], axes[1], axes[2])));
		scale = resultScale;
		return true;
	}

	glm::quat EulerDegreesToQuat(const glm::vec3& eulerDegrees)
	{
		return glm::quat(glm::radians(eulerDegrees));
	}

	glm::vec3 QuatToEulerDegrees(const glm::quat& rotation)
	{
		// glm::quat(euler) is Rz * Ry * Rx. Extract all three angles from the matrix with one shared
		// decision at the singularity (glm::eulerAngles decides per angle and is wrong near yaw +-90).
		float z = 0.0f;
		float y = 0.0f;
		float x = 0.0f;
		glm::extractEulerAngleZYX(glm::mat4_cast(glm::normalize(rotation)), z, y, x);
		return glm::degrees(glm::vec3(x, y, z));
	}

	glm::quat LookRotation(const glm::vec3& direction, const glm::vec3& up)
	{
		const float length = glm::length(direction);
		if (length < Epsilon || !std::isfinite(length))
			return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

		const glm::vec3 forward = direction / length;
		glm::vec3 right = glm::cross(forward, up);
		if (glm::length(right) < Epsilon)
		{
			// Looking straight along `up`: any perpendicular right axis works.
			right = glm::cross(forward, std::abs(forward.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f));
		}
		right = glm::normalize(right);
		const glm::vec3 trueUp = glm::cross(right, forward);

		// Columns: local X, Y and Z (= -forward) in world space.
		return glm::normalize(glm::quat_cast(glm::mat3(right, trueUp, -forward)));
	}

	bool IsFinite(const glm::vec3& value)
	{
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	}

	bool IsFinite(const glm::quat& value)
	{
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
	}

	bool IsFinite(const glm::mat4& value)
	{
		for (int column = 0; column < 4; column++)
		{
			for (int row = 0; row < 4; row++)
			{
				if (!std::isfinite(value[column][row]))
					return false;
			}
		}
		return true;
	}

	float SaturateToFloat(double value)
	{
		if (!std::isfinite(value))
			return static_cast<float>(value); // NaN and infinities are representable
		constexpr double max = static_cast<double>(std::numeric_limits<float>::max());
		return static_cast<float>(std::clamp(value, -max, max));
	}

	bool IsFiniteFloat(double value)
	{
		return std::isfinite(value) && std::abs(value) <= static_cast<double>(std::numeric_limits<float>::max());
	}

}
