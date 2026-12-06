#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Melaphyre {

	// A local transform as animation evaluates it.
	struct TransformPose
	{
		glm::vec3 Translation = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 Scale = glm::vec3(1.0f);
	};

	namespace AnimationMath {

		// Spherical interpolation along the shorter arc (`b` is negated when the quaternions point away
		// from each other), at constant angular speed; nearly parallel inputs fall back to a normalized
		// lerp. The result is normalized.
		glm::quat Slerp(const glm::quat& a, const glm::quat& b, float t);
		// Normalized linear interpolation along the shorter arc: cheaper than Slerp, exact at the end
		// points and monotonic in between (pose blending).
		glm::quat Nlerp(const glm::quat& a, const glm::quat& b, float t);
		// Blends two poses: translation and scale lerped, rotation by Nlerp. `weight` 0 = a, 1 = b.
		TransformPose Blend(const TransformPose& a, const TransformPose& b, float weight);
		// The rotation about `axis` (unit length) contained in `rotation` (swing-twist decomposition);
		// identity when the rotation is a half turn about an axis perpendicular to `axis`.
		glm::quat Twist(const glm::quat& rotation, const glm::vec3& axis);
		// The signed angle (radians, -pi..pi) of a rotation about +Y, from its twist about +Y.
		float YawAngle(const glm::quat& rotation);

	}

}
