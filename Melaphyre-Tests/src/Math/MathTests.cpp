#include <doctest/doctest.h>

#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Math/Projection.h"

#include <glm/gtc/matrix_transform.hpp>

using namespace Melaphyre;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float epsilon = 1e-4f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(epsilon)));
	}

	// Two quaternions describe the same rotation when they are equal up to sign.
	bool SameRotation(const glm::quat& a, const glm::quat& b, float epsilon = 1e-4f)
	{
		return std::abs(std::abs(glm::dot(glm::normalize(a), glm::normalize(b))) - 1.0f) < epsilon;
	}

	float DepthOf(const glm::mat4& projection, const glm::vec3& viewPoint)
	{
		const glm::vec4 clip = projection * glm::vec4(viewPoint, 1.0f);
		return clip.z / clip.w;
	}

}

TEST_SUITE("Math")
{
	TEST_CASE("Math: compose and decompose round-trip, including non-uniform and mirrored scale")
	{
		const glm::vec3 translations[] = { { 0, 0, 0 }, { 1.5f, -2.0f, 30.0f } };
		const glm::vec3 eulers[] = { { 0, 0, 0 }, { 30, 45, 60 }, { -80, 10, 170 } };
		const glm::vec3 scales[] = { { 1, 1, 1 }, { 2, 0.5f, 3 }, { -1, 2, 2 } };

		for (const glm::vec3& translation : translations)
		{
			for (const glm::vec3& euler : eulers)
			{
				for (const glm::vec3& scale : scales)
				{
					const glm::quat rotation = Math::EulerDegreesToQuat(euler);
					const glm::mat4 transform = Math::ComposeTransform(translation, rotation, scale);

					glm::vec3 t, s;
					glm::quat r;
					REQUIRE(Math::DecomposeTransform(transform, t, r, s));
					CHECK(Near(t, translation));
					// The recomposed matrix must equal the original (scale sign may move between axes).
					const glm::mat4 recomposed = Math::ComposeTransform(t, r, s);
					for (int column = 0; column < 4; column++)
						CHECK(Near(glm::vec3(recomposed[column]), glm::vec3(transform[column])));
					if (scale.x > 0.0f)
					{
						CHECK(Near(s, scale));
						CHECK(SameRotation(r, rotation));
					}
				}
			}
		}
	}

	TEST_CASE("Math: decompose rejects degenerate and projective matrices")
	{
		glm::vec3 t(9.0f), s(9.0f);
		glm::quat r(1, 0, 0, 0);
		CHECK_FALSE(Math::DecomposeTransform(glm::scale(glm::mat4(1.0f), glm::vec3(1, 0, 1)), t, r, s));
		CHECK_FALSE(Math::DecomposeTransform(glm::perspective(1.0f, 1.0f, 0.1f, 10.0f), t, r, s));
		CHECK(t == glm::vec3(9.0f)); // outputs untouched on failure

		glm::mat4 nan(1.0f);
		nan[3][0] = std::numeric_limits<float>::quiet_NaN();
		CHECK_FALSE(Math::DecomposeTransform(nan, t, r, s));
	}

	TEST_CASE("Math: Euler degrees round-trip away from gimbal lock")
	{
		const glm::vec3 eulers[] = { { 10, 20, 30 }, { -45, 60, -120 }, { 89, 0, 0 }, { 0, -89, 45 } };
		for (const glm::vec3& euler : eulers)
		{
			const glm::quat rotation = Math::EulerDegreesToQuat(euler);
			const glm::vec3 back = Math::QuatToEulerDegrees(rotation);
			CHECK(SameRotation(Math::EulerDegreesToQuat(back), rotation));
		}
	}

	TEST_CASE("Math: directions and LookRotation follow the -Z forward convention")
	{
		const glm::quat identity(1, 0, 0, 0);
		CHECK(Near(Math::GetForward(identity), { 0, 0, -1 }));
		CHECK(Near(Math::GetRight(identity), { 1, 0, 0 }));
		CHECK(Near(Math::GetUp(identity), { 0, 1, 0 }));

		const glm::vec3 directions[] = { { 1, 0, 0 }, { 0, 0, 1 }, { 1, 1, 1 }, { 0, 1, 0 }, { 0, -1, 0 } };
		for (const glm::vec3& direction : directions)
		{
			const glm::quat rotation = Math::LookRotation(direction);
			CHECK(Near(Math::GetForward(rotation), glm::normalize(direction)));
			CHECK(std::abs(glm::length(rotation) - 1.0f) < 1e-4f);
		}
		CHECK(SameRotation(Math::LookRotation(glm::vec3(0.0f)), identity));
	}

	TEST_CASE("AABB: expand, contain, intersect and transform")
	{
		AABB box;
		CHECK_FALSE(box.IsValid());
		box.Expand({ -1, -1, -1 });
		box.Expand({ 1, 2, 3 });
		CHECK(box.IsValid());
		CHECK(box.GetCenter() == glm::vec3(0, 0.5f, 1));
		CHECK(box.Contains({ 0, 0, 0 }));
		CHECK_FALSE(box.Contains({ 0, 3, 0 }));
		CHECK(box.Intersects(AABB({ 0.5f, 0.5f, 0.5f }, { 5, 5, 5 })));
		CHECK_FALSE(box.Intersects(AABB({ 2, 0, 0 }, { 3, 1, 1 })));
		CHECK_FALSE(box.Intersects(AABB()));

		const AABB unit({ -1, -1, -1 }, { 1, 1, 1 });
		const glm::mat4 transform = Math::ComposeTransform({ 10, 0, 0 }, Math::EulerDegreesToQuat({ 0, 45, 0 }), { 2, 1, 1 });
		const AABB transformed = unit.Transformed(transform);
		// Every transformed corner lies inside the result.
		for (int corner = 0; corner < 8; corner++)
		{
			const glm::vec3 local(corner & 1 ? 1 : -1, corner & 2 ? 1 : -1, corner & 4 ? 1 : -1);
			const glm::vec3 world = glm::vec3(transform * glm::vec4(local, 1.0f));
			CHECK(transformed.Contains(world + glm::sign(transformed.GetCenter() - world) * 1e-4f));
		}
		CHECK_FALSE(AABB().Transformed(transform).IsValid());
	}

	TEST_CASE("Ray: box, plane, sphere and triangle intersections")
	{
		const Ray ray({ 0, 0, 5 }, { 0, 0, -1 });
		const AABB box({ -1, -1, -1 }, { 1, 1, 1 });
		REQUIRE(ray.Intersect(box).has_value());
		CHECK(*ray.Intersect(box) == doctest::Approx(4.0f));
		CHECK_FALSE(Ray({ 0, 5, 5 }, { 0, 0, -1 }).Intersect(box).has_value());
		CHECK(*Ray({ 0, 0, 0 }, { 1, 0, 0 }).Intersect(box) == doctest::Approx(0.0f)); // starts inside

		const Plane ground = Plane::FromPointNormal({ 0, 0, 0 }, { 0, 1, 0 });
		CHECK(*Ray({ 0, 10, 0 }, { 0, -2, 0 }).Intersect(ground) == doctest::Approx(5.0f));
		CHECK_FALSE(Ray({ 0, 10, 0 }, { 1, 0, 0 }).Intersect(ground).has_value());
		CHECK_FALSE(Ray({ 0, 10, 0 }, { 0, 1, 0 }).Intersect(ground).has_value());

		CHECK(*ray.IntersectSphere({ 0, 0, 0 }, 1.0f) == doctest::Approx(4.0f));
		CHECK_FALSE(ray.IntersectSphere({ 3, 0, 0 }, 1.0f).has_value());
		CHECK_FALSE(Ray({ 0, 0, 5 }, { 0, 0, 1 }).IntersectSphere({ 0, 0, 0 }, 1.0f).has_value());

		CHECK(*ray.IntersectTriangle({ -1, -1, 0 }, { 1, -1, 0 }, { 0, 1, 0 }) == doctest::Approx(5.0f));
		CHECK(*ray.IntersectTriangle({ -1, -1, 0 }, { 0, 1, 0 }, { 1, -1, 0 }) == doctest::Approx(5.0f)); // back face
		CHECK_FALSE(ray.IntersectTriangle({ 2, 2, 0 }, { 3, 2, 0 }, { 2, 3, 0 }).has_value());
	}

	TEST_CASE("Projection: reversed Z maps near to 1 and far to 0")
	{
		const glm::mat4 perspective = Projection::PerspectiveReversedZ(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
		CHECK(DepthOf(perspective, { 0, 0, -0.1f }) == doctest::Approx(1.0f));
		CHECK(DepthOf(perspective, { 0, 0, -100.0f }) == doctest::Approx(0.0f).epsilon(1e-5));
		CHECK(DepthOf(perspective, { 0, 0, -1.0f }) > DepthOf(perspective, { 0, 0, -10.0f }));

		const glm::mat4 infinite = Projection::PerspectiveInfiniteReversedZ(glm::radians(60.0f), 1.0f, 0.1f);
		CHECK(DepthOf(infinite, { 0, 0, -0.1f }) == doctest::Approx(1.0f));
		CHECK(DepthOf(infinite, { 0, 0, -1e6f }) > 0.0f);

		const glm::mat4 orthographic = Projection::OrthographicReversedZ(-5, 5, -5, 5, 0.5f, 50.0f);
		CHECK(DepthOf(orthographic, { 0, 0, -0.5f }) == doctest::Approx(1.0f));
		CHECK(DepthOf(orthographic, { 0, 0, -50.0f }) == doctest::Approx(0.0f).epsilon(1e-5));
		const glm::vec4 corner = orthographic * glm::vec4(5, 5, -1, 1);
		CHECK(corner.x == doctest::Approx(1.0f));
		CHECK(corner.y == doctest::Approx(1.0f));
	}

	TEST_CASE("Frustum: culling with conventional, reversed and infinite projections")
	{
		const glm::mat4 view = glm::lookAt(glm::vec3(0, 0, 10), glm::vec3(0), glm::vec3(0, 1, 0));
		const glm::mat4 projections[] = {
			glm::perspectiveRH_ZO(glm::radians(60.0f), 1.0f, 0.1f, 100.0f),
			Projection::PerspectiveReversedZ(glm::radians(60.0f), 1.0f, 0.1f, 100.0f),
			Projection::PerspectiveInfiniteReversedZ(glm::radians(60.0f), 1.0f, 0.1f),
		};

		for (const glm::mat4& projection : projections)
		{
			const Frustum frustum = Frustum::FromMatrix(projection * view);
			CHECK(frustum.Contains({ 0, 0, 0 }));
			CHECK_FALSE(frustum.Contains({ 0, 0, 20 }));    // behind the camera
			CHECK_FALSE(frustum.Contains({ 100, 0, 0 }));   // far to the side
			CHECK(frustum.Intersects(AABB({ -1, -1, -1 }, { 1, 1, 1 })));
			CHECK_FALSE(frustum.Intersects(AABB({ 50, -1, -1 }, { 52, 1, 1 })));
			CHECK(frustum.IntersectsSphere({ 0, 0, 0 }, 1.0f));
			CHECK_FALSE(frustum.IntersectsSphere({ 0, 0, 30 }, 1.0f));
		}

		const Frustum finite = Frustum::FromMatrix(projections[1] * view);
		CHECK_FALSE(finite.Contains({ 0, 0, -200 })); // beyond the far plane
		const Frustum infinite = Frustum::FromMatrix(projections[2] * view);
		CHECK(infinite.Contains({ 0, 0, -1000 }));
	}
}
