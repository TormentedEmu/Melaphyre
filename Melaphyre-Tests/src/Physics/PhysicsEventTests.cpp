#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// Calls back into physics and the scene from inside the event dispatch.
	class ReentrantHandler final : public IPhysicsContactHandler
	{
	public:
		ReentrantHandler(PhysicsScene& physics, Entity push, Entity destroy)
			: m_Physics(physics), m_Push(push), m_Destroy(destroy)
		{
		}

		void OnCollision(const CollisionEvent& event) override
		{
			if (event.Phase != ContactPhase::Enter)
				return;
			Calls++;
			m_Physics.AddForce(m_Push, glm::vec3(0.0f, 10.0f, 0.0f), ForceMode::Impulse);
			if (m_Destroy.IsValid())
				m_Destroy.GetScene()->DestroyEntity(m_Destroy);
			RaycastHit hit;
			m_Physics.Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 100.0f, hit);
		}

		void OnTrigger(const TriggerEvent&) override {}

		int Calls = 0;
	private:
		PhysicsScene& m_Physics;
		Entity m_Push;
		Entity m_Destroy;
	};

	std::vector<std::string> RunEventScene(uint32_t steps)
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 1000);
		Entity trigger = world.CreateStaticBox("Zone", glm::vec3(3.0f, 1.0f, 0.0f), glm::vec3(2.0f), 3000);
		trigger.GetComponent<BoxColliderComponent>().IsTrigger = true;
		for (int i = 0; i < 6; i++)
		{
			Entity box = world.CreateDynamicBox(fmt::format("Box{}", i), glm::vec3(0.3f * static_cast<float>(i), 1.0f + 1.1f * static_cast<float>(i), 0.0f), glm::vec3(1.0f), 2000 + static_cast<uint64_t>(i));
			box.GetComponent<BoxColliderComponent>().Friction = 0.2f;
		}
		Entity ball = world.CreateDynamicSphere("Ball", glm::vec3(-6.0f, 1.0f, 0.0f), 0.4f, 4000);
		world.Start();
		world.GetPhysics().SetLinearVelocity(ball, glm::vec3(12.0f, 2.0f, 0.0f));
		world.Step(steps);
		return world.GetEvents().GetLog();
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("Physics events: a box dropped on the floor enters, stays, sleeps silently and exits when launched")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 1000);
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(1.0f), 2000);
		world.Start();
		RecordingHandler& events = world.GetEvents();

		REQUIRE(world.StepUntilSleeping(box));
		CHECK(events.Count(false, ContactPhase::Enter, "Floor", "Box") == 1);
		CHECK(events.Count(false, ContactPhase::Stay, "Floor", "Box") > 5);
		CHECK(events.Count(false, ContactPhase::Exit, "Floor", "Box") == 0);
		const RecordingHandler::Record& enter = events.GetRecords().front();
		CHECK(enter.Phase == ContactPhase::Enter);
		// A is the smaller UUID (the floor); the normal points from A to B (up) and the impulse pushes B up.
		CHECK(enter.A == "Floor");
		CHECK(enter.Collision.Normal.y == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(enter.Collision.Impulse.y > 0.0f);
		CHECK(enter.Collision.RelativeVelocity.y < 0.0f);
		CHECK(enter.Collision.Point.y == doctest::Approx(0.0f).epsilon(0.05));
		CHECK(enter.Collision.BodyEntityB == box);

		// Asleep: no Stay and no Exit.
		events.Clear();
		world.Step(30);
		CHECK(events.GetRecords().empty());

		// Woken and launched: the contact ends once (no new Enter on waking).
		world.GetPhysics().AddForce(box, glm::vec3(0.0f, 8.0f, 0.0f), ForceMode::VelocityChange);
		world.Step(10);
		CHECK(events.Count(false, ContactPhase::Enter, "Floor", "Box") == 0);
		CHECK(events.Count(false, ContactPhase::Exit, "Floor", "Box") == 1);
		world.Step(120);
		CHECK(events.Count(false, ContactPhase::Enter, "Floor", "Box") == 1);
	}

	TEST_CASE("Physics events: a body passes through a static trigger")
	{
		PhysicsTestWorld world;
		Entity zone = world.CreateStaticBox("Zone", glm::vec3(0.0f), glm::vec3(2.0f), 1000);
		zone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity ball = world.CreateDynamicSphere("Ball", glm::vec3(-5.0f, 0.0f, 0.0f), 0.25f, 2000);
		ball.GetComponent<RigidbodyComponent>().UseGravity = false;
		world.Start();
		world.GetPhysics().SetLinearVelocity(ball, glm::vec3(10.0f, 0.0f, 0.0f));
		world.Step(90);

		RecordingHandler& events = world.GetEvents();
		CHECK(events.Count(true, ContactPhase::Enter, "Zone", "Ball") == 1);
		CHECK(events.Count(true, ContactPhase::Stay, "Zone", "Ball") > 2);
		CHECK(events.Count(true, ContactPhase::Exit, "Zone", "Ball") == 1);
		CHECK(events.Count(false, "Zone", "Ball") == 0);
		const std::vector<std::string>& log = events.GetLog();
		REQUIRE(log.size() >= 3);
		CHECK(log.front() == "trigger enter Zone Ball");
		CHECK(log.back() == "trigger exit Zone Ball");
		CHECK(events.GetRecords().front().TriggerData.OtherBodyEntity == ball);
		// The ball flew through.
		CHECK(world.GetBodyPosition(ball).x > 5.0f);
	}

	TEST_CASE("Physics events: a body asleep in a trigger stays inside without Stay events")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 1000);
		Entity zone = world.CreateStaticBox("Zone", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(4.0f, 2.0f, 4.0f), 3000);
		zone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f), 2000);
		box.GetComponent<RigidbodyComponent>().Interpolate = false;
		world.Start();
		RecordingHandler& events = world.GetEvents();

		REQUIRE(world.StepUntilSleeping(box));
		CHECK(events.Count(true, ContactPhase::Enter, "Zone", "Box") == 1);
		events.Clear();
		world.Step(60);
		CHECK(events.Count(true, "Zone", "Box") == 0);

		// Pushed out sideways: one Exit.
		world.GetPhysics().SetLinearVelocity(box, glm::vec3(20.0f, 0.0f, 0.0f));
		world.Step(30);
		CHECK(events.Count(true, ContactPhase::Exit, "Zone", "Box") == 1);
		CHECK(events.Count(true, ContactPhase::Enter, "Zone", "Box") == 0);
	}

	TEST_CASE("Physics events: kinematic triggers see static colliders, statics never meet statics")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Wall", glm::vec3(0.0f), glm::vec3(1.0f), 1000);
		Entity probe = world.CreateDynamicBox("Probe", glm::vec3(0.0f), glm::vec3(2.0f), 2000);
		probe.GetComponent<BoxColliderComponent>().IsTrigger = true;
		probe.GetComponent<RigidbodyComponent>().IsKinematic = true;

		world.CreateStaticBox("Pillar", glm::vec3(10.0f, 0.0f, 0.0f), glm::vec3(1.0f), 3000);
		Entity staticZone = world.CreateStaticBox("StaticZone", glm::vec3(10.0f, 0.0f, 0.0f), glm::vec3(2.0f), 4000);
		staticZone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity otherZone = world.CreateStaticBox("OtherZone", glm::vec3(10.5f, 0.0f, 0.0f), glm::vec3(2.0f), 5000);
		otherZone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		world.Start();
		world.Step(10);

		RecordingHandler& events = world.GetEvents();
		CHECK(events.Count(true, ContactPhase::Enter, "Probe", "Wall") == 1);
		CHECK(events.Count(true, "StaticZone", "Pillar") == 0);
		CHECK(events.Count(true, "StaticZone", "OtherZone") == 0);
		CHECK(events.Count(false, "Probe", "Wall") == 0);
	}

	TEST_CASE("Physics events: a trigger child of a rigidbody reports without colliding")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 1000);
		Entity body = world.CreateDynamicBox("Body", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(1.0f), 2000);
		Entity sensor = world.GetScene().CreateEntityWithUUID(UUID(3000), "Sensor", body);
		SphereColliderComponent& sphere = sensor.AddComponent<SphereColliderComponent>();
		sphere.Radius = 1.5f;
		sphere.IsTrigger = true;
		world.Start();
		world.Step(120);

		// The solid box rests on the floor; the larger trigger sphere sinks into it.
		CHECK(world.GetBodyPosition(body).y == doctest::Approx(0.5f).epsilon(0.02));
		RecordingHandler& events = world.GetEvents();
		CHECK(events.Count(false, ContactPhase::Enter, "Floor", "Body") == 1);
		CHECK(events.Count(true, ContactPhase::Enter, "Sensor", "Floor") == 1);
		CHECK(events.Count(false, "Floor", "Sensor") == 0);
		for (const RecordingHandler::Record& record : events.GetRecords())
		{
			if (record.Trigger)
			{
				CHECK(record.A == "Sensor");
				CHECK(record.TriggerData.TriggerBodyEntity == body);
			}
		}
	}

	TEST_CASE("Physics events: destroying an entity inside a trigger exits right away")
	{
		PhysicsTestWorld world;
		Entity zone = world.CreateStaticBox("Zone", glm::vec3(0.0f), glm::vec3(4.0f), 1000);
		zone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f), glm::vec3(1.0f), 2000);
		box.GetComponent<RigidbodyComponent>().UseGravity = false;
		world.Start();
		world.Step(5);
		RecordingHandler& events = world.GetEvents();
		REQUIRE(events.Count(true, ContactPhase::Enter, "Zone", "Box") == 1);

		events.Clear();
		world.GetScene().DestroyEntity(box);
		world.Step();
		// The step still reports the box inside; its destruction at the end of the frame ends the
		// contact, delivered while the destroyed entity is still valid (so its name is known).
		REQUIRE(events.GetLog().size() == 2);
		CHECK(events.GetLog().front() == "trigger stay Zone Box");
		CHECK(events.GetLog().back() == "trigger exit Zone Box");
		CHECK_FALSE(box.IsValid());
		world.Step(5);
		CHECK(events.GetLog().size() == 2);
	}

	TEST_CASE("Physics events: contact event masks")
	{
		PhysicsTestWorld world;
		Entity floorA = world.CreateStaticBox("FloorA", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f), 1000);
		Entity boxA = world.CreateDynamicBox("BoxA", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f), 2000);
		world.CreateStaticBox("FloorB", glm::vec3(10.0f, -0.5f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f), 3000);
		world.CreateDynamicBox("BoxB", glm::vec3(10.0f, 1.0f, 0.0f), glm::vec3(1.0f), 4000);
		Entity floorC = world.CreateStaticBox("FloorC", glm::vec3(20.0f, -0.5f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f), 5000);
		Entity boxC = world.CreateDynamicBox("BoxC", glm::vec3(20.0f, 1.0f, 0.0f), glm::vec3(1.0f), 6000);
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		physics.SetContactEventMask(floorA, ContactEventMask::None);
		physics.SetContactEventMask(boxA, ContactEventMask::None);
		physics.SetContactEventMask(floorC, ContactEventMask::None);
		physics.SetContactEventMask(boxC, ContactEventMask::CollisionEnter);
		CHECK(physics.GetContactEventMask(boxC) == ContactEventMask::CollisionEnter);
		world.Step(60);

		RecordingHandler& events = world.GetEvents();
		CHECK(events.Count(false, "FloorA", "BoxA") == 0);
		CHECK(events.Count(false, ContactPhase::Enter, "FloorB", "BoxB") == 1);
		CHECK(events.Count(false, ContactPhase::Stay, "FloorB", "BoxB") > 0);
		CHECK(events.Count(false, ContactPhase::Enter, "FloorC", "BoxC") == 1);
		CHECK(events.Count(false, ContactPhase::Stay, "FloorC", "BoxC") == 0);
	}

	TEST_CASE("Physics events: a sliding box enters, stays and exits in order")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ledge", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f), 1000);
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 0.55f, 0.0f), glm::vec3(1.0f), 2000);
		box.GetComponent<BoxColliderComponent>().Friction = 0.0f;
		world.Start();
		world.Step(5);
		world.GetPhysics().SetLinearVelocity(box, glm::vec3(4.0f, 0.0f, 0.0f));
		world.Step(90);

		std::vector<ContactPhase> phases;
		for (const RecordingHandler::Record& record : world.GetEvents().GetRecords())
			phases.push_back(record.Phase);
		REQUIRE(phases.size() >= 3);
		CHECK(phases.front() == ContactPhase::Enter);
		CHECK(phases.back() == ContactPhase::Exit);
		CHECK(std::count(phases.begin(), phases.end(), ContactPhase::Enter) == 1);
		CHECK(std::count(phases.begin(), phases.end(), ContactPhase::Exit) == 1);
	}

	TEST_CASE("Physics events: handlers may call physics and destroy entities during dispatch")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 1000);
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f), 2000);
		Entity victim = world.CreateDynamicBox("Victim", glm::vec3(5.0f, 1.0f, 0.0f), glm::vec3(1.0f), 3000);
		world.Start();
		ReentrantHandler handler(world.GetPhysics(), box, victim);
		world.GetPhysics().AddContactHandler(handler);
		world.Step(40);
		world.GetPhysics().RemoveContactHandler(handler);

		CHECK(handler.Calls >= 1);
		CHECK_FALSE(victim.IsValid());
		// The impulse from inside the handler lifted the box at the next step.
		CHECK(world.GetEvents().Count(false, ContactPhase::Exit, "Floor", "Box") >= 1);
	}

	TEST_CASE("Physics events: the event order is identical across runs and worker counts")
	{
		std::vector<std::string> single, multi, again;
		{
			ScopedPhysicsWorkers workers(0);
			single = RunEventScene(240);
		}
		{
			ScopedPhysicsWorkers workers(4);
			multi = RunEventScene(240);
			again = RunEventScene(240);
		}
		CHECK(single.size() > 20);
		CHECK(single == multi);
		CHECK(multi == again);
	}
}
