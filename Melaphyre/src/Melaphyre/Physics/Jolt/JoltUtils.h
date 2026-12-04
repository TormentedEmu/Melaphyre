#pragma once

// Private to Melaphyre/Physics: conversions between glm and Jolt. Jolt's SIMD types (Vec3, Quat,
// RVec3: 16-byte aligned) never become members of engine structs (MSVC C4324 under /W4 /WX); values
// are stored as glm and converted at the call site.

#include <Jolt/Jolt.h>

#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Real.h>
#include <Jolt/Math/Vec3.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Melaphyre {

	inline JPH::Vec3 ToJolt(const glm::vec3& v)
	{
		return JPH::Vec3(v.x, v.y, v.z);
	}

	inline JPH::RVec3 ToJoltR(const glm::vec3& v)
	{
		return JPH::RVec3(v.x, v.y, v.z);
	}

	// Jolt stores quaternions as x, y, z, w.
	inline JPH::Quat ToJolt(const glm::quat& q)
	{
		return JPH::Quat(q.x, q.y, q.z, q.w);
	}

	inline glm::vec3 FromJolt(JPH::Vec3Arg v)
	{
		return glm::vec3(v.GetX(), v.GetY(), v.GetZ());
	}

#ifdef JPH_DOUBLE_PRECISION
	inline glm::vec3 FromJolt(JPH::DVec3Arg v)
	{
		return glm::vec3(static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ()));
	}
#endif

	inline glm::quat FromJolt(JPH::QuatArg q)
	{
		return glm::quat::wxyz(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
	}

}
