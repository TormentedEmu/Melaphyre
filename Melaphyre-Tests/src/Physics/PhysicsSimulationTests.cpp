#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

TEST_SUITE("Physics")
{
	TEST_CASE("Physics: a falling body follows free fall, then rests on the ground")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		box.GetComponent<RigidbodyComponent>().LinearDamping = 0.0f;
		box.GetComponent<RigidbodyComponent>().Interpolate = false;
		world.Start();

		// Jolt integrates velocity first (symplectic Euler): y(n) = y0 - g·dt²·n(n+1)/2.
		for (int n = 1; n <= 30; n++)
		{
			world.Step();
			const float expected = 10.0f - 9.81f * FixedStep * FixedStep * static_cast<float>(n * (n + 1)) / 2.0f;
			CHECK(world.GetBodyPosition(box).y == doctest::Approx(expected).epsilon(1e-5));
		}
		// Without interpolation the transform shows the simulated pose right away.
		CHECK(world.GetTransformPosition(box).y == doctest::Approx(world.GetBodyPosition(box).y));

		REQUIRE(world.StepUntilSleeping(box));
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(0.5f).epsilon(0.01));
		CHECK(world.GetTransformPosition(box).y == doctest::Approx(0.5f).epsilon(0.01));
	}

	TEST_CASE("Physics: restitution makes a ball bounce back up")
	{
		PhysicsTestWorld world;
		Entity ground = world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		ground.GetComponent<BoxColliderComponent>().Restitution = 1.0f;
		Entity ball = world.CreateDynamicSphere("Ball", glm::vec3(0.0f, 3.0f, 0.0f), 0.5f);
		ball.GetComponent<SphereColliderComponent>().Restitution = 1.0f;
		ball.GetComponent<RigidbodyComponent>().LinearDamping = 0.0f;
		// Restitution combines as the average (Unity's default): a dull ball needs a dull floor.
		world.CreateStaticBox("DullGround", glm::vec3(30.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		Entity dull = world.CreateDynamicSphere("Dull", glm::vec3(30.0f, 3.0f, 0.0f), 0.5f);
		world.Start();

		float lowest = 3.0f;
		float highestAfterBounce = 0.0f;
		float dullHighestAfterBounce = 0.0f;
		bool bounced = false;
		for (int i = 0; i < 120; i++)
		{
			world.Step();
			const float y = world.GetBodyPosition(ball).y;
			if (!bounced && y > lowest + 0.01f)
				bounced = true;
			lowest = std::min(lowest, y);
			if (bounced)
			{
				highestAfterBounce = std::max(highestAfterBounce, y);
				dullHighestAfterBounce = std::max(dullHighestAfterBounce, world.GetBodyPosition(dull).y);
			}
		}
		CHECK(bounced);
		CHECK(highestAfterBounce > 2.0f);
		CHECK(dullHighestAfterBounce < 0.6f);
	}

	TEST_CASE("Physics: render interpolation and teleports")
	{
		PhysicsTestWorld world;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		world.Start();

		world.Step();
		const float first = world.GetBodyPosition(box).y;
		world.Step();
		const float second = world.GetBodyPosition(box).y;
		// Frames of exactly one step leave alpha at 0: the transform shows the previous step.
		CHECK(world.GetTransformPosition(box).y == doctest::Approx(first));
		world.GetPhysics().Interpolate(0.5f);
		CHECK(world.GetTransformPosition(box).y == doctest::Approx(0.5f * (first + second)));
		world.GetPhysics().Interpolate(1.0f);
		CHECK(world.GetTransformPosition(box).y == doctest::Approx(second));

		// A teleport resets the history: no smear from the old place.
		box.GetTransform().Translation = glm::vec3(100.0f, 10.0f, 0.0f);
		world.Step();
		CHECK(world.GetTransformPosition(box).x == doctest::Approx(100.0f));
		CHECK(world.GetBodyPosition(box).x == doctest::Approx(100.0f));
	}

	TEST_CASE("Physics: editing a dynamic body's transform teleports it and keeps its velocity")
	{
		PhysicsTestWorld world;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f), glm::vec3(1.0f));
		RigidbodyComponent& rigidbody = box.GetComponent<RigidbodyComponent>();
		rigidbody.UseGravity = false;
		rigidbody.LinearDamping = 0.0f;
		rigidbody.Interpolate = false;
		world.Start();
		world.GetPhysics().SetLinearVelocity(box, glm::vec3(5.0f, 0.0f, 0.0f));
		world.Step();

		box.GetTransform().Translation = glm::vec3(50.0f, 0.0f, 0.0f);
		world.Step();
		CHECK(world.GetBodyPosition(box).x == doctest::Approx(50.0f + 5.0f * FixedStep));
		CHECK(world.GetPhysics().GetLinearVelocity(box).x == doctest::Approx(5.0f));
		CHECK(world.GetTransformPosition(box).x == doctest::Approx(50.0f + 5.0f * FixedStep));
	}

	TEST_CASE("Physics: kinematic bodies follow transform edits and MovePosition")
	{
		PhysicsTestWorld world;
		Entity platform = world.CreateDynamicBox("Platform", glm::vec3(0.0f), glm::vec3(1.0f));
		platform.GetComponent<RigidbodyComponent>().IsKinematic = true;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		CHECK(physics.GetBodyInfo(platform)->Type == PhysicsBodyType::Kinematic);

		platform.GetTransform().Translation = glm::vec3(1.0f, 0.0f, 0.0f);
		world.Step();
		CHECK(world.GetBodyPosition(platform).x == doctest::Approx(1.0f));
		// Regression: MoveKinematic leaves a velocity behind; without a new target the body stops.
		world.Step(2);
		CHECK(world.GetBodyPosition(platform).x == doctest::Approx(1.0f));
		CHECK(physics.GetLinearVelocity(platform) == glm::vec3(0.0f));
		CHECK(world.GetTransformPosition(platform).x == doctest::Approx(1.0f));

		// MovePosition: the body arrives in one step and the transform is interpolated.
		REQUIRE(physics.MovePosition(platform, glm::vec3(2.0f, 0.0f, 0.0f)));
		world.Step();
		CHECK(world.GetBodyPosition(platform).x == doctest::Approx(2.0f));
		physics.Interpolate(0.5f);
		CHECK(world.GetTransformPosition(platform).x == doctest::Approx(1.5f));
		world.Step();
		CHECK(world.GetTransformPosition(platform).x == doctest::Approx(2.0f));
		CHECK(world.GetBodyPosition(platform).x == doctest::Approx(2.0f));

		// Forces and velocity writes do not move kinematic bodies.
		CHECK_FALSE(physics.AddForce(platform, glm::vec3(100.0f, 0.0f, 0.0f), ForceMode::Impulse));
		CHECK_FALSE(physics.SetLinearVelocity(platform, glm::vec3(1.0f, 0.0f, 0.0f)));
		world.Step(5);
		CHECK(world.GetBodyPosition(platform).x == doctest::Approx(2.0f));
	}

	TEST_CASE("Physics: a kinematic body pushes dynamic bodies")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		Entity crate = world.CreateDynamicBox("Crate", glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(1.0f));
		Entity pusher = world.CreateDynamicBox("Pusher", glm::vec3(-2.0f, 0.5f, 0.0f), glm::vec3(1.0f));
		pusher.GetComponent<RigidbodyComponent>().IsKinematic = true;
		world.Start();
		world.Step(30);

		for (int i = 1; i <= 60; i++)
		{
			world.GetPhysics().MovePosition(pusher, glm::vec3(-2.0f + 0.05f * static_cast<float>(i), 0.5f, 0.0f));
			world.Step();
		}
		CHECK(world.GetBodyPosition(pusher).x == doctest::Approx(1.0f));
		CHECK(world.GetBodyPosition(crate).x > 1.4f);
	}

	TEST_CASE("Physics: moving or destroying a static floor wakes what sleeps on it")
	{
		PhysicsTestWorld world;
		Entity ground = world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f));
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(1.0f));
		Entity floor = world.CreateStaticBox("Floor", glm::vec3(10.0f, -0.5f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f));
		Entity other = world.CreateDynamicBox("Other", glm::vec3(10.0f, 0.5f, 0.0f), glm::vec3(1.0f));
		world.Start();
		REQUIRE(world.StepUntilSleeping(box));
		REQUIRE(world.StepUntilSleeping(other));

		ground.GetTransform().Translation = glm::vec3(0.0f, -3.5f, 0.0f);
		world.GetScene().DestroyEntity(floor);
		world.Step();
		CHECK_FALSE(world.GetPhysics().IsSleeping(box));
		CHECK_FALSE(world.GetPhysics().IsSleeping(other));
		world.Step(60);
		CHECK(world.GetBodyPosition(box).y < -1.0f);
		CHECK(world.GetBodyPosition(other).y < -1.0f);
	}

	TEST_CASE("Physics: a rigidbody under a moving parent writes its local transform")
	{
		PhysicsTestWorld world;
		Entity parent = world.CreateEntity("Parent", glm::vec3(10.0f, 0.0f, 0.0f));
		parent.GetTransform().SetRotation(glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
		Entity child = world.GetScene().CreateEntity("Child", parent);
		child.GetTransform().Translation = glm::vec3(1.0f, 5.0f, 0.0f);
		child.AddComponent<BoxColliderComponent>();
		child.AddComponent<RigidbodyComponent>().Interpolate = false;
		world.Start();
		// Local (1, 0, 0) under a parent turned 90° about Y is world (0, 0, -1).
		CHECK(glm::distance(world.GetBodyPosition(child), glm::vec3(10.0f, 5.0f, -1.0f)) < 1e-4f);

		world.Step(10);
		const glm::vec3 body = world.GetBodyPosition(child);
		CHECK(body.y < 5.0f);
		CHECK(glm::distance(world.GetTransformPosition(child), body) < 1e-4f);
		CHECK(child.GetTransform().Translation.x == doctest::Approx(1.0f));
		CHECK(child.GetTransform().Translation.y == doctest::Approx(body.y));

		// Moving the parent moves the child's transform, which teleports the body (Unity).
		parent.GetTransform().Translation.x = 15.0f;
		world.Step();
		CHECK(world.GetBodyPosition(child).x == doctest::Approx(15.0f));
		CHECK(world.GetBodyPosition(child).z == doctest::Approx(-1.0f));
	}
}
