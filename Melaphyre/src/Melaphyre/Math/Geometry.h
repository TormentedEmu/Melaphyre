#pragma once

#include <glm/glm.hpp>

#include <array>
#include <limits>
#include <optional>

namespace Melaphyre {

	// An axis-aligned bounding box. The default box is empty (Min > Max) and grows with Expand().
	struct AABB
	{
		glm::vec3 Min = glm::vec3(std::numeric_limits<float>::max());
		glm::vec3 Max = glm::vec3(std::numeric_limits<float>::lowest());

		AABB() = default;
		AABB(const glm::vec3& min, const glm::vec3& max)
			: Min(min), Max(max)
		{
		}

		bool IsValid() const { return Min.x <= Max.x && Min.y <= Max.y && Min.z <= Max.z; }
		glm::vec3 GetCenter() const { return (Min + Max) * 0.5f; }
		glm::vec3 GetSize() const { return Max - Min; }
		glm::vec3 GetExtents() const { return (Max - Min) * 0.5f; }

		void Expand(const glm::vec3& point);
		void Expand(const AABB& other);
		bool Contains(const glm::vec3& point) const;
		bool Intersects(const AABB& other) const;

		// The box enclosing this box after an affine transform (Arvo's method). An invalid box stays
		// invalid.
		AABB Transformed(const glm::mat4& transform) const;
	};

	// The plane dot(Normal, p) + Distance = 0. Positive signed distances are on the Normal side.
	struct Plane
	{
		glm::vec3 Normal = glm::vec3(0.0f, 1.0f, 0.0f);
		float Distance = 0.0f;

		Plane() = default;
		Plane(const glm::vec3& normal, float distance)
			: Normal(normal), Distance(distance)
		{
		}

		static Plane FromPointNormal(const glm::vec3& point, const glm::vec3& normal);

		float GetSignedDistance(const glm::vec3& point) const { return glm::dot(Normal, point) + Distance; }
		// Scales the equation so the normal has unit length; a zero normal is left unchanged.
		Plane Normalized() const;
	};

	struct Ray
	{
		glm::vec3 Origin = glm::vec3(0.0f);
		glm::vec3 Direction = glm::vec3(0.0f, 0.0f, -1.0f); // not required to be unit length

		Ray() = default;
		Ray(const glm::vec3& origin, const glm::vec3& direction)
			: Origin(origin), Direction(direction)
		{
		}

		glm::vec3 GetPoint(float t) const { return Origin + Direction * t; }

		// Each intersection returns the smallest t >= 0 along Direction, or std::nullopt. A ray that
		// starts inside a box or sphere hits it at t = 0.
		std::optional<float> Intersect(const AABB& box) const;
		std::optional<float> Intersect(const Plane& plane) const;
		std::optional<float> IntersectSphere(const glm::vec3& center, float radius) const;
		// Double-sided Möller–Trumbore test.
		std::optional<float> IntersectTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) const;
	};

	// The six planes of a view-projection matrix with a [0, 1] depth range (conventional or
	// reversed Z, finite or infinite far plane). Plane normals point into the frustum.
	struct Frustum
	{
		enum PlaneIndex
		{
			Left = 0,
			Right,
			Bottom,
			Top,
			Near,
			Far,
			PlaneCount
		};

		std::array<Plane, PlaneCount> Planes;

		static Frustum FromMatrix(const glm::mat4& viewProjection);

		bool Contains(const glm::vec3& point) const;
		bool Intersects(const AABB& box) const;
		bool IntersectsSphere(const glm::vec3& center, float radius) const;
	};

}
