#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// Engine conventions (Docs/Architecture.md §4.3): right-handed, +Y up, -Z forward, angles in
// radians in code and in degrees in files and the inspector. Euler angles use glm's convention:
// q = glm::quat(radians(euler)), i.e. a rotation about X, then Y, then Z (fixed axes).

namespace Melaphyre::Math {

	inline constexpr float Epsilon = 1e-6f;

	// T * R * S.
	glm::mat4 ComposeTransform(const glm::vec3& translation, const glm::quat& rotation, const glm::vec3& scale);

	// Splits an affine transform into translation, rotation and scale. A negative determinant
	// (mirroring) is expressed as a negative X scale; shear is discarded (the closest rotation is
	// kept). Returns false and leaves the outputs untouched when the matrix is not affine, not finite,
	// or degenerate (a zero-length, collinear or coplanar axis).
	bool DecomposeTransform(const glm::mat4& transform, glm::vec3& translation, glm::quat& rotation, glm::vec3& scale);

	glm::quat EulerDegreesToQuat(const glm::vec3& eulerDegrees);
	glm::vec3 QuatToEulerDegrees(const glm::quat& rotation);

	// The world directions a rotation maps the local axes to.
	inline glm::vec3 GetForward(const glm::quat& rotation)
	{
		return rotation * glm::vec3(0.0f, 0.0f, -1.0f);
	}
	inline glm::vec3 GetRight(const glm::quat& rotation)
	{
		return rotation * glm::vec3(1.0f, 0.0f, 0.0f);
	}
	inline glm::vec3 GetUp(const glm::quat& rotation)
	{
		return rotation * glm::vec3(0.0f, 1.0f, 0.0f);
	}

	// A rotation whose forward (-Z) points along `direction` with `up` as close to +Y as possible.
	// Returns the identity for a zero direction.
	glm::quat LookRotation(const glm::vec3& direction, const glm::vec3& up = glm::vec3(0.0f, 1.0f, 0.0f));

	bool IsFinite(const glm::vec3& value);
	bool IsFinite(const glm::quat& value);
	bool IsFinite(const glm::mat4& value);

	// A double as a float without undefined behaviour: finite values beyond the float range become
	// +-FLT_MAX (a plain cast of those is undefined); NaN and infinities stay what they are.
	float SaturateToFloat(double value);
	// True when `value` is finite and inside the float range, so a cast to float is defined.
	bool IsFiniteFloat(double value);

}
