#include "mppch.h"
#include "Geometry.h"

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	void AABB::Expand(const glm::vec3& point)
	{
		Min = glm::min(Min, point);
		Max = glm::max(Max, point);
	}

	void AABB::Expand(const AABB& other)
	{
		if (!other.IsValid())
			return;
		Min = glm::min(Min, other.Min);
		Max = glm::max(Max, other.Max);
	}

	bool AABB::Contains(const glm::vec3& point) const
	{
		return point.x >= Min.x && point.x <= Max.x && point.y >= Min.y && point.y <= Max.y && point.z >= Min.z && point.z <= Max.z;
	}

	bool AABB::Intersects(const AABB& other) const
	{
		if (!IsValid() || !other.IsValid())
			return false;
		return Min.x <= other.Max.x && Max.x >= other.Min.x && Min.y <= other.Max.y && Max.y >= other.Min.y && Min.z <= other.Max.z && Max.z >= other.Min.z;
	}

	AABB AABB::Transformed(const glm::mat4& transform) const
	{
		if (!IsValid())
			return {};

		const glm::vec3 translation(transform[3]);
		AABB result(translation, translation);
		for (int column = 0; column < 3; column++)
		{
			for (int row = 0; row < 3; row++)
			{
				const float a = transform[column][row] * Min[column];
				const float b = transform[column][row] * Max[column];
				result.Min[row] += std::min(a, b);
				result.Max[row] += std::max(a, b);
			}
		}
		return result;
	}

	Plane Plane::FromPointNormal(const glm::vec3& point, const glm::vec3& normal)
	{
		const glm::vec3 unitNormal = glm::normalize(normal);
		return Plane(unitNormal, -glm::dot(unitNormal, point));
	}

	Plane Plane::Normalized() const
	{
		const float length = glm::length(Normal);
		if (length <= 0.0f)
			return *this;
		return Plane(Normal / length, Distance / length);
	}

	std::optional<float> Ray::Intersect(const AABB& box) const
	{
		if (!box.IsValid())
			return std::nullopt;

		float tMin = 0.0f;
		float tMax = std::numeric_limits<float>::max();
		for (int axis = 0; axis < 3; axis++)
		{
			if (std::abs(Direction[axis]) < 1e-12f)
			{
				// Parallel to this slab: a miss unless the origin lies within it.
				if (Origin[axis] < box.Min[axis] || Origin[axis] > box.Max[axis])
					return std::nullopt;
				continue;
			}

			const float inverse = 1.0f / Direction[axis];
			float t0 = (box.Min[axis] - Origin[axis]) * inverse;
			float t1 = (box.Max[axis] - Origin[axis]) * inverse;
			if (t0 > t1)
				std::swap(t0, t1);
			tMin = std::max(tMin, t0);
			tMax = std::min(tMax, t1);
			if (tMin > tMax)
				return std::nullopt;
		}
		return tMin;
	}

	std::optional<float> Ray::Intersect(const Plane& plane) const
	{
		const float denominator = glm::dot(plane.Normal, Direction);
		if (std::abs(denominator) < 1e-12f)
			return std::nullopt;
		const float t = -plane.GetSignedDistance(Origin) / denominator;
		if (t < 0.0f)
			return std::nullopt;
		return t;
	}

	std::optional<float> Ray::IntersectSphere(const glm::vec3& center, float radius) const
	{
		const glm::vec3 offset = Origin - center;
		const float a = glm::dot(Direction, Direction);
		if (a <= 0.0f)
			return std::nullopt;
		const float b = glm::dot(offset, Direction);
		const float c = glm::dot(offset, offset) - radius * radius;
		if (c <= 0.0f)
			return 0.0f; // the origin is inside the sphere

		const float discriminant = b * b - a * c;
		if (discriminant < 0.0f || b > 0.0f)
			return std::nullopt;
		return (-b - std::sqrt(discriminant)) / a;
	}

	std::optional<float> Ray::IntersectTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) const
	{
		const glm::vec3 edge1 = b - a;
		const glm::vec3 edge2 = c - a;
		const glm::vec3 p = glm::cross(Direction, edge2);
		const float determinant = glm::dot(edge1, p);
		if (std::abs(determinant) < 1e-12f)
			return std::nullopt;

		const float inverse = 1.0f / determinant;
		const glm::vec3 s = Origin - a;
		const float u = glm::dot(s, p) * inverse;
		if (u < 0.0f || u > 1.0f)
			return std::nullopt;

		const glm::vec3 q = glm::cross(s, edge1);
		const float v = glm::dot(Direction, q) * inverse;
		if (v < 0.0f || u + v > 1.0f)
			return std::nullopt;

		const float t = glm::dot(edge2, q) * inverse;
		if (t < 0.0f)
			return std::nullopt;
		return t;
	}

	Frustum Frustum::FromMatrix(const glm::mat4& viewProjection)
	{
		// Gribb-Hartmann extraction. glm is column-major: row i is (m[0][i], m[1][i], m[2][i], m[3][i]).
		auto row = [&](int index) {
			return glm::vec4(viewProjection[0][index], viewProjection[1][index], viewProjection[2][index], viewProjection[3][index]);
		};
		const glm::vec4 r0 = row(0);
		const glm::vec4 r1 = row(1);
		const glm::vec4 r2 = row(2);
		const glm::vec4 r3 = row(3);

		auto toPlane = [](const glm::vec4& equation) {
			return Plane(glm::vec3(equation), equation.w).Normalized();
		};

		Frustum frustum;
		frustum.Planes[Left] = toPlane(r3 + r0);
		frustum.Planes[Right] = toPlane(r3 - r0);
		frustum.Planes[Bottom] = toPlane(r3 + r1);
		frustum.Planes[Top] = toPlane(r3 - r1);
		// With a [0, 1] depth range the clip-space conditions are 0 <= z and z <= w, whichever of them
		// is the near plane (reversed Z swaps them; an infinite far plane makes one never cull).
		frustum.Planes[Near] = toPlane(r2);
		frustum.Planes[Far] = toPlane(r3 - r2);
		return frustum;
	}

	bool Frustum::Contains(const glm::vec3& point) const
	{
		for (const Plane& plane : Planes)
		{
			if (plane.GetSignedDistance(point) < 0.0f)
				return false;
		}
		return true;
	}

	bool Frustum::Intersects(const AABB& box) const
	{
		if (!box.IsValid())
			return false;

		for (const Plane& plane : Planes)
		{
			// The box corner farthest along the plane normal.
			const glm::vec3 positive(plane.Normal.x >= 0.0f ? box.Max.x : box.Min.x,
				plane.Normal.y >= 0.0f ? box.Max.y : box.Min.y,
				plane.Normal.z >= 0.0f ? box.Max.z : box.Min.z);
			if (plane.GetSignedDistance(positive) < 0.0f)
				return false;
		}
		return true;
	}

	bool Frustum::IntersectsSphere(const glm::vec3& center, float radius) const
	{
		for (const Plane& plane : Planes)
		{
			if (plane.GetSignedDistance(center) < -radius)
				return false;
		}
		return true;
	}

}
