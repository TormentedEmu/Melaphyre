#include "mppch.h"
#include "Math.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Melaphyre::Math {

	namespace {

		// A unit vector perpendicular to the unit vector `direction`.
		glm::vec3 AnyPerpendicular(const glm::vec3& direction)
		{
			const glm::vec3 other = std::abs(direction.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
			return glm::normalize(glm::cross(direction, other));
		}

		// `current` moved towards `target` by at most `maxDelta` (away from it for a negative one).
		float MoveTowards(float current, float target, float maxDelta)
		{
			const float delta = target - current;
			if (std::abs(delta) <= maxDelta)
				return target;
			return current + (delta < 0.0f ? -maxDelta : maxDelta);
		}

	}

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

	glm::quat FromToRotation(const glm::vec3& from, const glm::vec3& to)
	{
		const float fromLength = glm::length(from);
		const float toLength = glm::length(to);
		if (fromLength < Epsilon || toLength < Epsilon || !std::isfinite(fromLength) || !std::isfinite(toLength))
			return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

		const glm::vec3 start = from / fromLength;
		const glm::vec3 end = to / toLength;
		const float cosine = glm::dot(start, end);
		// Opposite directions have no shortest arc: half a turn about any axis perpendicular to them.
		if (cosine < -1.0f + Epsilon)
			return glm::angleAxis(glm::pi<float>(), AnyPerpendicular(start));

		// The quaternion half-way between no rotation and twice the angle: (1 + cos, sin * axis).
		const glm::vec3 axis = glm::cross(start, end);
		return glm::normalize(glm::quat(1.0f + cosine, axis.x, axis.y, axis.z));
	}

	glm::quat RotateTowards(const glm::quat& from, const glm::quat& to, float maxRadians)
	{
		const glm::quat start = glm::normalize(from);
		glm::quat end = glm::normalize(to);
		// One rotation has two quaternions: the nearer one makes the turn the shortest.
		glm::quat delta = glm::conjugate(start) * end;
		if (delta.w < 0.0f)
		{
			end = -end;
			delta = -delta;
		}
		// atan2 keeps small angles exact, where acos of a dot product near 1 does not.
		const float angle = 2.0f * std::atan2(glm::length(glm::vec3(delta.x, delta.y, delta.z)), delta.w);
		if (angle < Epsilon)
			return end;
		// glm::slerp is not clamped: a negative limit turns away.
		return glm::normalize(glm::slerp(start, end, std::min(1.0f, maxRadians / angle)));
	}

	glm::vec3 RotateTowards(const glm::vec3& current, const glm::vec3& target, float maxRadians, float maxMagnitudeDelta)
	{
		const float currentLength = glm::length(current);
		const float targetLength = glm::length(target);
		if (currentLength < Epsilon || targetLength < Epsilon)
		{
			// No direction to turn from or to: the vector moves along the line to the target.
			const glm::vec3 delta = target - current;
			const float distance = glm::length(delta);
			if (distance <= maxMagnitudeDelta || distance < Epsilon)
				return target;
			return current + delta / distance * maxMagnitudeDelta;
		}

		const glm::vec3 from = current / currentLength;
		const glm::vec3 to = target / targetLength;
		const float length = std::max(MoveTowards(currentLength, targetLength, maxMagnitudeDelta), 0.0f);
		const glm::vec3 normal = glm::cross(from, to);
		const float sine = glm::length(normal);
		const float angle = std::atan2(sine, glm::dot(from, to));
		if (angle < Epsilon)
			return to * length;
		// Opposite directions have no plane to turn in: any perpendicular axis.
		const glm::vec3 axis = sine < Epsilon ? AnyPerpendicular(from) : normal / sine;
		return glm::angleAxis(std::min(maxRadians, angle), axis) * from * length;
	}

	double SmoothDamp(double current, double target, double& velocity, double smoothTime, double maxSpeed, double deltaTime)
	{
		if (!(deltaTime > 0.0))
			return current;

		smoothTime = std::max(smoothTime, 0.0001);
		const double omega = 2.0 / smoothTime;
		const double x = omega * deltaTime;
		const double decay = 1.0 / (1.0 + x + 0.48 * x * x + 0.235 * x * x * x);
		// The distance left, limited so that the speed stays below maxSpeed.
		const double maxChange = maxSpeed * smoothTime;
		const double change = std::min(std::max(current - target, -maxChange), maxChange);
		const double limitedTarget = current - change;
		const double step = (velocity + omega * change) * deltaTime;
		velocity = (velocity - omega * step) * decay;
		double result = limitedTarget + (change + step) * decay;
		// Never past the target.
		if ((target - current > 0.0) == (result > target))
		{
			result = target;
			velocity = 0.0;
		}
		return result;
	}

	glm::vec3 SmoothDamp(const glm::vec3& current, const glm::vec3& target, glm::vec3& velocity, float smoothTime, float maxSpeed, float deltaTime)
	{
		if (!(deltaTime > 0.0f))
			return current;

		smoothTime = std::max(smoothTime, 0.0001f);
		const float omega = 2.0f / smoothTime;
		const float x = omega * deltaTime;
		const float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
		// The distance left, limited so that the speed stays below maxSpeed.
		glm::vec3 change = current - target;
		const float maxChange = maxSpeed * smoothTime;
		const float distance = glm::length(change);
		if (distance > maxChange && distance > 0.0f)
			change *= std::max(maxChange, 0.0f) / distance;
		const glm::vec3 limitedTarget = current - change;
		const glm::vec3 step = (velocity + omega * change) * deltaTime;
		velocity = (velocity - omega * step) * decay;
		glm::vec3 result = limitedTarget + (change + step) * decay;
		// Never past the target.
		if (glm::dot(target - current, result - target) > 0.0f)
		{
			result = target;
			velocity = glm::vec3(0.0f);
		}
		return result;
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
