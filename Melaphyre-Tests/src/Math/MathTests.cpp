#include <doctest/doctest.h>

#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Math/Projection.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <limits>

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

	TEST_CASE("Math: FromToRotation turns one direction into another, also opposite and zero ones")
	{
		const glm::vec3 from = glm::normalize(glm::vec3(1.0f, 2.0f, -0.5f));
		const glm::vec3 to = glm::normalize(glm::vec3(-0.3f, 0.4f, 2.0f));
		CHECK(Near(Math::FromToRotation(from, to) * from, to, 1e-5f));
		// Lengths do not matter, and the turn is the shortest one: a quarter turn about +Y here.
		CHECK(SameRotation(Math::FromToRotation(glm::vec3(0.0f, 0.0f, -3.0f), glm::vec3(-0.5f, 0.0f, 0.0f)), glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f))));
		CHECK(SameRotation(Math::FromToRotation(from, from * 4.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
		// Opposite directions: half a turn about some perpendicular axis, for every axis of the frame.
		for (const glm::vec3& axis : { glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f), from })
		{
			const glm::quat half = Math::FromToRotation(axis, -axis);
			CHECK(Math::IsFinite(half));
			CHECK(Near(half * axis, -axis, 1e-5f));
		}
		CHECK(SameRotation(Math::FromToRotation(glm::vec3(0.0f), to), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
		CHECK(SameRotation(Math::FromToRotation(from, glm::vec3(0.0f)), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
	}

	TEST_CASE("Math: RotateTowards turns rotations and vectors by a limited angle and never past the target")
	{
		const glm::vec3 up(0.0f, 1.0f, 0.0f);
		const glm::quat start = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		const glm::quat quarter = glm::angleAxis(glm::radians(90.0f), up);
		CHECK(SameRotation(Math::RotateTowards(start, quarter, glm::radians(30.0f)), glm::angleAxis(glm::radians(30.0f), up)));
		CHECK(SameRotation(Math::RotateTowards(start, quarter, glm::radians(500.0f)), quarter));
		CHECK(SameRotation(Math::RotateTowards(quarter, quarter, glm::radians(30.0f)), quarter));
		CHECK(SameRotation(Math::RotateTowards(start, quarter, 0.0f), start));
		// A negative limit turns away.
		CHECK(SameRotation(Math::RotateTowards(start, quarter, glm::radians(-30.0f)), glm::angleAxis(glm::radians(-30.0f), up)));
		// The shortest way: 350 degrees about +Y is 10 degrees the other way, whichever quaternion names it.
		const glm::quat nearlyAround = glm::angleAxis(glm::radians(350.0f), up);
		CHECK(SameRotation(Math::RotateTowards(start, nearlyAround, glm::radians(4.0f)), glm::angleAxis(glm::radians(-4.0f), up)));
		CHECK(SameRotation(Math::RotateTowards(start, -nearlyAround, glm::radians(4.0f)), glm::angleAxis(glm::radians(-4.0f), up)));
		// Small steps add up exactly: 90 steps of one degree arrive, and the next one stays.
		glm::quat stepped = start;
		for (int i = 0; i < 45; i++)
			stepped = Math::RotateTowards(stepped, quarter, glm::radians(1.0f));
		CHECK(SameRotation(stepped, glm::angleAxis(glm::radians(45.0f), up), 1e-5f));
		for (int i = 0; i < 46; i++)
			stepped = Math::RotateTowards(stepped, quarter, glm::radians(1.0f));
		CHECK(SameRotation(stepped, quarter, 1e-6f));
		// Quaternions that are not unit length count as the rotations they name.
		CHECK(SameRotation(Math::RotateTowards(start * 3.0f, quarter * 0.5f, glm::radians(30.0f)), glm::angleAxis(glm::radians(30.0f), up)));

		// Vectors: the direction turns, the length moves, each by its own limit.
		const glm::vec3 forward(0.0f, 0.0f, -1.0f);
		const glm::vec3 right(1.0f, 0.0f, 0.0f);
		CHECK(Near(Math::RotateTowards(forward, right * 3.0f, glm::radians(45.0f), 0.5f), glm::normalize(glm::vec3(1.0f, 0.0f, -1.0f)) * 1.5f, 1e-5f));
		CHECK(Near(Math::RotateTowards(forward, right * 3.0f, glm::radians(180.0f), 10.0f), right * 3.0f, 1e-5f));
		CHECK(Near(Math::RotateTowards(forward * 2.0f, forward * 5.0f, glm::radians(45.0f), 1.0f), forward * 3.0f, 1e-5f));
		CHECK(Near(Math::RotateTowards(forward, right, 0.0f, 0.0f), forward, 1e-6f));
		// Opposite directions turn through some perpendicular direction and keep their length.
		const glm::vec3 turned = Math::RotateTowards(forward, -forward, glm::radians(90.0f), 0.0f);
		CHECK(Math::IsFinite(turned));
		CHECK(glm::length(turned) == doctest::Approx(1.0f));
		CHECK(glm::dot(turned, forward) == doctest::Approx(0.0f).epsilon(1e-5));
		// Without a direction on one side only the length moves, along the line to the target.
		CHECK(Near(Math::RotateTowards(glm::vec3(0.0f), right * 4.0f, glm::radians(10.0f), 1.0f), right, 1e-6f));
		CHECK(Near(Math::RotateTowards(right * 4.0f, glm::vec3(0.0f), glm::radians(10.0f), 1.0f), right * 3.0f, 1e-6f));
		CHECK(Near(Math::RotateTowards(right * 0.5f, glm::vec3(0.0f), glm::radians(10.0f), 1.0f), glm::vec3(0.0f), 1e-6f));
	}

	TEST_CASE("Math: SmoothDamp approaches its target without overshooting, limited by the largest speed")
	{
		// One step of the spring (Game Programming Gems 4, 1.10) from rest.
		double velocity = 0.0;
		CHECK(Math::SmoothDamp(0.0, 10.0, velocity, 1.0, std::numeric_limits<double>::infinity(), 0.1) == doctest::Approx(0.1726340616503439));
		CHECK(velocity == doctest::Approx(3.275788646116552));
		// The largest speed limits how far the target may pull.
		velocity = 0.0;
		CHECK(Math::SmoothDamp(0.0, 10.0, velocity, 1.0, 2.0, 0.1) == doctest::Approx(0.03452681233006882));
		CHECK(velocity == doctest::Approx(0.6551577292233105));

		// Over frames: closer every step, never past the target, there after a few smooth times.
		double value = 0.0;
		velocity = 0.0;
		for (int frame = 0; frame < 300; frame++)
		{
			const double next = Math::SmoothDamp(value, 10.0, velocity, 0.5, std::numeric_limits<double>::infinity(), 1.0 / 60.0);
			CHECK(next >= value);
			CHECK(next <= 10.0);
			value = next;
			if (frame == 59)
				CHECK(value == doctest::Approx(9.080639669989893));
		}
		CHECK(value == doctest::Approx(10.0).epsilon(1e-6));
		CHECK(std::abs(velocity) < 1e-4);

		// A step longer than the way left stops at the target with no speed, from either side.
		velocity = -500.0;
		CHECK(Math::SmoothDamp(10.5, 10.0, velocity, 0.01, std::numeric_limits<double>::infinity(), 1.0) == 10.0);
		CHECK(velocity == 0.0);
		velocity = 500.0;
		CHECK(Math::SmoothDamp(9.5, 10.0, velocity, 0.01, std::numeric_limits<double>::infinity(), 1.0) == 10.0);
		CHECK(velocity == 0.0);
		// No time, no change; a smooth time of zero is the shortest one, not a division by zero.
		velocity = 3.0;
		CHECK(Math::SmoothDamp(1.0, 10.0, velocity, 0.5, 100.0, 0.0) == 1.0);
		CHECK(Math::SmoothDamp(1.0, 10.0, velocity, 0.5, 100.0, -1.0) == 1.0);
		CHECK(velocity == 3.0);
		velocity = 0.0;
		CHECK(std::isfinite(Math::SmoothDamp(1.0, 10.0, velocity, 0.0, std::numeric_limits<double>::infinity(), 1.0 / 60.0)));
		CHECK(std::isfinite(velocity));

		// Vectors follow the same spring along the line to the target.
		glm::vec3 position(0.0f);
		glm::vec3 speed(0.0f);
		const glm::vec3 target(3.0f, -4.0f, 12.0f);
		position = Math::SmoothDamp(position, target, speed, 1.0f, std::numeric_limits<float>::infinity(), 0.1f);
		CHECK(Near(position, target * 0.01726340617f, 1e-5f));
		CHECK(Near(speed, target * 0.3275788646f, 1e-4f));
		for (int frame = 0; frame < 600; frame++)
		{
			const glm::vec3 next = Math::SmoothDamp(position, target, speed, 0.5f, std::numeric_limits<float>::infinity(), 1.0f / 60.0f);
			CHECK(glm::distance(next, target) <= glm::distance(position, target) + 1e-5f);
			position = next;
		}
		CHECK(Near(position, target, 1e-3f));
		// The largest speed bounds the first step: 13 away with at most 2 a second for a tenth of a second.
		position = glm::vec3(0.0f);
		speed = glm::vec3(0.0f);
		position = Math::SmoothDamp(position, target, speed, 1.0f, 2.0f, 0.1f);
		CHECK(glm::length(position) == doctest::Approx(0.03452681f).epsilon(1e-4));
		CHECK(glm::length(position) < 2.0f * 0.1f);
		speed = glm::vec3(1.0f);
		CHECK(Near(Math::SmoothDamp(position, target, speed, 0.5f, 10.0f, 0.0f), position, 0.0f));
		CHECK(Near(speed, glm::vec3(1.0f), 0.0f));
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
