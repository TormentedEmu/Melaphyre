#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/SceneSystem.h"

// Regression tests for problems found in review.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	size_t IndexOf(const std::vector<std::string>& log, const std::string& line, size_t from = 0)
	{
		for (size_t i = from; i < log.size(); i++)
		{
			if (log[i] == line)
				return i;
		}
		return log.size();
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("Physics regression: interpolation never overwrites a transform edited after the step")
	{
		PhysicsTestWorld world;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		world.Start();
		world.Step(3);

		// A script respawns the body in OnUpdate; render interpolation runs afterwards.
		box.GetTransform().Translation = glm::vec3(50.0f, 10.0f, 0.0f);
		world.GetPhysics().Interpolate(0.5f);
		CHECK(world.GetTransformPosition(box).x == doctest::Approx(50.0f));
		world.Step();
		CHECK(world.GetBodyPosition(box).x == doctest::Approx(50.0f));
		CHECK(world.GetTransformPosition(box).x == doctest::Approx(50.0f));
	}

	TEST_CASE("Physics regression: a body moved from its transform in the fixed step reaches its full speed, interpolated or not")
	{
		// What scripts do in OnFixedUpdate: body:MovePosition(self.transform.position + velocity * dt). The
		// interpolated transform used to show the previous step there, so the body went at half its speed.
		struct Mover final : ISceneSystem
		{
			Scene& Owner;
			Entity Body;
			std::vector<float> Seen; // the transform in OnUpdate

			Mover(Scene& scene, Entity body)
				: Owner(scene), Body(body)
			{
			}

			float GetX() const { return Owner.GetWorldTransform(Body)[3].x; }
			void OnFixedUpdate(Timestep step) override
			{
				static_cast<void>(PhysicsScene::Get(Owner)->MovePosition(Body, glm::vec3(GetX() + 2.0f * step.GetSeconds(), 0.0f, 0.0f)));
			}
			void OnUpdate(Timestep) override { Seen.push_back(GetX()); }
		};

		for (bool interpolate : { true, false })
		{
			CAPTURE(interpolate);
			PhysicsTestWorld world;
			Entity platform = world.CreateDynamicBox("Platform", glm::vec3(0.0f), glm::vec3(1.0f));
			RigidbodyComponent& body = platform.GetComponent<RigidbodyComponent>();
			body.IsKinematic = true;
			body.Interpolate = interpolate;
			SceneSystemDescriptor descriptor;
			descriptor.Name = "TestMover";
			descriptor.Order = 100; // before physics, like the scripts
			descriptor.Create = [&platform](Scene& scene) { return CreateScope<Mover>(scene, platform); };
			SceneSystemRegistry::Register(std::move(descriptor));
			world.Start();
			SceneSystemRegistry::Unregister("TestMover");

			world.Step(60);
			CHECK(world.GetBodyPosition(platform).x == doctest::Approx(2.0f).epsilon(0.001));
			// Frames of one and a half steps, then two and a half: several fixed steps in one frame.
			world.GetScene().OnUpdateRuntime(1.5f * FixedStep);
			world.GetScene().OnUpdateRuntime(2.5f * FixedStep);
			CHECK(world.GetBodyPosition(platform).x == doctest::Approx(2.0f + 4.0f * 2.0f * FixedStep).epsilon(0.001));

			// OnUpdate sees this frame's pose: interpolated, it is at most one step behind the simulation
			// (it used to be the previous frame's, and cameras that follow a body lagged).
			const auto* mover = dynamic_cast<const Mover*>(world.GetScene().GetSystem("TestMover"));
			REQUIRE(mover != nullptr);
			const float step = 2.0f * FixedStep;
			CHECK(mover->Seen[59] == doctest::Approx(interpolate ? 2.0f - step : 2.0f).epsilon(0.001));
			CHECK(mover->Seen[60] == doctest::Approx(interpolate ? 2.0f + 0.5f * step : 2.0f + step).epsilon(0.001));
			CHECK(mover->Seen[61] == doctest::Approx(interpolate ? 2.0f + 3.0f * step : 2.0f + 4.0f * step).epsilon(0.001));
		}
	}

	TEST_CASE("Physics regression: flat static triggers need no volume")
	{
		PhysicsTestWorld world;
		Entity plane = world.CreateStaticBox("Plane", glm::vec3(0.0f), glm::vec3(4.0f, 0.0f, 4.0f), 100);
		plane.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity ball = world.CreateDynamicSphere("Ball", glm::vec3(0.0f, 2.0f, 0.0f), 0.5f, 200);
		world.Start();
		const std::optional<PhysicsBodyInfo> info = world.GetPhysics().GetBodyInfo(plane);
		REQUIRE(info.has_value());
		CHECK(info->HasTriggerBody);
		world.Step(60);
		CHECK(world.GetEvents().Count(true, ContactPhase::Enter, "Plane", "Ball") == 1);
		CHECK(world.GetBodyPosition(ball).y < -1.0f);
	}

	TEST_CASE("Physics regression: a recreated body exits before it enters again")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 100);
		Entity body = world.CreateDynamicBox("Body", glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(1.0f), 200);
		Entity child = world.GetScene().CreateEntityWithUUID(UUID(300), "Child", body);
		child.GetTransform().Translation = glm::vec3(0.0f, 1.5f, 0.0f);
		child.AddComponent<SphereColliderComponent>();
		world.Start();
		world.Step(30);
		RecordingHandler& events = world.GetEvents();
		REQUIRE(events.Count(false, ContactPhase::Enter, "Floor", "Body") == 1);

		// A trigger next to solid colliders changes the body's layout: the body is recreated.
		events.Clear();
		child.GetComponent<SphereColliderComponent>().IsTrigger = true;
		world.Step();
		const std::vector<std::string>& log = events.GetLog();
		const size_t exit = IndexOf(log, "collision exit Floor Body");
		const size_t enter = IndexOf(log, "collision enter Floor Body");
		REQUIRE(exit < log.size());
		REQUIRE(enter < log.size());
		CHECK(exit < enter);
	}

	TEST_CASE("Physics regression: every collider of a compound body reports its own contacts")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 100);
		Entity table = world.CreateEntity("Table", glm::vec3(0.0f, 1.0f, 0.0f), 200);
		table.AddComponent<RigidbodyComponent>();
		for (int i = 0; i < 2; i++)
		{
			Entity leg = world.GetScene().CreateEntityWithUUID(UUID(300 + static_cast<uint64_t>(i)), fmt::format("Leg{}", i), table);
			leg.GetTransform().Translation = glm::vec3(i == 0 ? -1.0f : 1.0f, -0.5f, 0.0f);
			leg.AddComponent<BoxColliderComponent>().Size = glm::vec3(0.2f, 1.0f, 1.0f);
		}
		world.Start();
		world.Step(60);
		CHECK(world.GetEvents().Count(false, ContactPhase::Enter, "Floor", "Leg0") == 1);
		CHECK(world.GetEvents().Count(false, ContactPhase::Enter, "Floor", "Leg1") == 1);
		CHECK(world.GetEvents().Count(false, ContactPhase::Exit, "Floor", "Leg0") == 0);
		CHECK(world.GetEvents().Count(false, ContactPhase::Exit, "Floor", "Leg1") == 0);
	}

	TEST_CASE("Physics regression: a parent scaled to zero does not write NaN into its rigidbody child")
	{
		PhysicsLogCapture log;
		PhysicsTestWorld world;
		Entity parent = world.CreateEntity("Hidden", glm::vec3(0.0f, 5.0f, 0.0f));
		Entity child = world.GetScene().CreateEntity("Child", parent);
		child.AddComponent<BoxColliderComponent>();
		child.AddComponent<RigidbodyComponent>().Interpolate = false;
		world.Start();
		world.Step(5);
		parent.GetTransform().Scale = glm::vec3(0.0f);
		world.Step(10);
		CHECK(Math::IsFinite(child.GetTransform().Translation));
		CHECK(log.Contains(LogLevel::Warning, "cannot be inverted"));
	}

	TEST_CASE("Physics regression: a teleport in the frame a body is recreated is kept")
	{
		PhysicsTestWorld world;
		Entity body = world.CreateDynamicBox("Body", glm::vec3(0.0f), glm::vec3(1.0f));
		body.GetComponent<RigidbodyComponent>().UseGravity = false;
		Entity child = world.GetScene().CreateEntity("Child", body);
		child.GetTransform().Translation = glm::vec3(0.0f, 2.0f, 0.0f);
		child.AddComponent<SphereColliderComponent>();
		world.Start();
		world.Step(2);

		body.GetTransform().Translation = glm::vec3(30.0f, 0.0f, 0.0f);
		child.GetComponent<SphereColliderComponent>().IsTrigger = true;
		world.Step();
		CHECK(world.GetBodyPosition(body).x == doctest::Approx(30.0f));
		CHECK(world.GetPhysics().GetBodyInfo(body)->ColliderCount == 2);
	}

	TEST_CASE("Physics regression: forces that overflow are rejected")
	{
		PhysicsLogCapture log;
		PhysicsTestWorld world;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f), glm::vec3(1.0f));
		box.GetComponent<RigidbodyComponent>().Mass = 1e9f;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		// Each argument is acceptable; scaled by the mass they are not.
		const glm::vec3 large(1e6f, 0.0f, 0.0f);
		CHECK(physics.AddForce(box, large, ForceMode::Force));
		CHECK_FALSE(physics.AddForce(box, large, ForceMode::Acceleration));
		CHECK_FALSE(physics.AddForceAtPosition(box, large, glm::vec3(0.0f), ForceMode::VelocityChange));
		CHECK_FALSE(physics.SetLinearVelocity(box, glm::vec3(1e30f, 0.0f, 0.0f)));
		// Accumulated angular accelerations overflow after enough calls; the overflowing call is refused.
		bool refused = false;
		for (int i = 0; i < 200 && !refused; i++)
			refused = !physics.AddTorque(box, glm::vec3(1e12f, 0.0f, 0.0f), ForceMode::Acceleration);
		CHECK(refused);
		CHECK(log.Contains(LogLevel::Warning, "not finite or larger than"));
		world.Step(5);
		CHECK(Math::IsFinite(world.GetBodyPosition(box)));
	}

	TEST_CASE("Physics regression: collision sub-steps keep a resting contact")
	{
		PhysicsSceneSpecification specification;
		specification.CollisionSteps = 3;
		PhysicsTestWorld world(specification);
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 100);
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(1.0f), 200);
		world.Start();
		REQUIRE(world.StepUntilSleeping(box));
		CHECK(world.GetEvents().Count(false, ContactPhase::Enter, "Floor", "Box") == 1);
		CHECK(world.GetEvents().Count(false, ContactPhase::Exit, "Floor", "Box") == 0);
	}

	TEST_CASE("Physics regression: a trigger pair touching two bodies of a static entity")
	{
		PhysicsTestWorld world;
		// A static entity with a solid box and a trigger sphere: two Jolt bodies, one entity.
		Entity pillar = world.CreateStaticBox("Pillar", glm::vec3(0.0f), glm::vec3(1.0f), 100);
		pillar.AddComponent<SphereColliderComponent>().IsTrigger = true;
		// A kinematic trigger overlapping both.
		Entity probe = world.CreateDynamicBox("Probe", glm::vec3(0.0f), glm::vec3(2.0f), 200);
		probe.GetComponent<BoxColliderComponent>().IsTrigger = true;
		probe.GetComponent<RigidbodyComponent>().IsKinematic = true;
		world.Start();
		world.Step(5);
		RecordingHandler& events = world.GetEvents();
		CHECK(events.Count(true, ContactPhase::Enter, "Pillar", "Probe") == 1);

		// Rebuilding the pillar's shapes while still overlapping: no Exit.
		pillar.GetComponent<BoxColliderComponent>().Size = glm::vec3(1.5f);
		world.Step(5);
		CHECK(events.Count(true, ContactPhase::Exit, "Pillar", "Probe") == 0);

		// Moving the probe away: exactly one Exit.
		probe.GetTransform().Translation = glm::vec3(20.0f, 0.0f, 0.0f);
		world.Step(5);
		CHECK(events.Count(true, ContactPhase::Exit, "Pillar", "Probe") == 1);
		CHECK(events.Count(true, ContactPhase::Enter, "Pillar", "Probe") == 1);
	}
}
