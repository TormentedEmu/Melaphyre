#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Physics/JointWireframes.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <vector>

// Joints as Jolt constraints (Docs/Design/Joints.md): deterministic scenes stepped at 1/60 s.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr float Step = 1.0f / 60.0f;

	class BreakRecorder final : public IPhysicsContactHandler
	{
	public:
		void OnCollision(const CollisionEvent&) override {}
		void OnTrigger(const TriggerEvent&) override {}
		void OnJointBreak(const JointBreakEvent& event) override { Breaks.push_back(event); }

		std::vector<JointBreakEvent> Breaks;
	};

	void NoDamping(Entity entity)
	{
		RigidbodyComponent& body = entity.GetComponent<RigidbodyComponent>();
		body.LinearDamping = 0.0f;
		body.AngularDamping = 0.0f;
		body.Interpolate = false;
	}

	float Distance(const glm::vec3& a, const glm::vec3& b)
	{
		return glm::length(a - b);
	}

	// A swinging chain of hinges and points after `steps` steps: every link's simulated position.
	std::vector<glm::vec3> SimulateChain(uint32_t steps)
	{
		PhysicsTestWorld world;
		std::vector<Entity> links;
		for (int i = 0; i < 5; i++)
		{
			Entity link = world.CreateDynamicBox(fmt::format("Link{}", i), glm::vec3(0.6f * static_cast<float>(i + 1), 4.0f, 0.0f), glm::vec3(0.4f, 0.1f, 0.1f), 7900 + static_cast<uint64_t>(i));
			if (i % 2 == 0)
			{
				HingeJointComponent& hinge = link.AddComponent<HingeJointComponent>();
				hinge.Axis = glm::vec3(0.0f, 0.0f, 1.0f);
				hinge.Anchor = glm::vec3(-0.6f, 0.0f, 0.0f);
				if (!links.empty())
					hinge.ConnectedBody = links.back().GetUUID();
			}
			else
			{
				PointJointComponent& point = link.AddComponent<PointJointComponent>();
				point.Anchor = glm::vec3(-0.6f, 0.0f, 0.0f);
				point.ConnectedBody = links.back().GetUUID();
			}
			links.push_back(link);
		}
		world.Start();
		world.Step(steps);
		std::vector<glm::vec3> positions;
		for (Entity link : links)
			positions.push_back(world.GetBodyPosition(link));
		return positions;
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("Joints: a motor swings a hinged door to its limit, where it stops")
	{
		PhysicsTestWorld world;
		// A 1 m wide door; its left edge (local x = -0.5) is hinged to the world about +Y.
		Entity door = world.CreateDynamicBox("Door", glm::vec3(0.5f, 1.0f, 0.0f), glm::vec3(1.0f, 2.0f, 0.1f), 7100);
		NoDamping(door);
		HingeJointComponent& hinge = door.AddComponent<HingeJointComponent>();
		hinge.Anchor = glm::vec3(-0.5f, 0.0f, 0.0f);
		hinge.Axis = glm::vec3(0.0f, 1.0f, 0.0f);
		hinge.UseLimits = true;
		hinge.MinAngle = 0.0f;
		hinge.MaxAngle = 60.0f;
		hinge.UseMotor = true;
		hinge.MotorTargetVelocity = 90.0f;
		hinge.MotorMaxTorque = 500.0f;
		world.Start();
		world.Step(1);
		REQUIRE(world.GetPhysics().GetJointCount() == 1);
		std::optional<JointState> state = world.GetPhysics().GetJointState(door, JointType::Hinge);
		REQUIRE(state.has_value());
		CHECK(state->Connected);

		world.Step(150);
		state = world.GetPhysics().GetJointState(door, JointType::Hinge);
		REQUIRE(state.has_value());
		CHECK(state->Angle == doctest::Approx(60.0f).epsilon(0.02));
		const glm::vec3 hingePoint(0.0f, 1.0f, 0.0f);
		const glm::vec3 center = world.GetBodyPosition(door);
		// The door turned about its hinge: its centre stays 0.5 m from it, at the hinge's height.
		CHECK(Distance(center, hingePoint) == doctest::Approx(0.5f).epsilon(0.01));
		CHECK(center.y == doctest::Approx(1.0f).epsilon(0.01));
		// Positive angles turn the door about +Y by the right-hand rule: +X towards -Z.
		CHECK(std::atan2(-center.z, center.x) == doctest::Approx(glm::radians(60.0f)).epsilon(0.03));

		// Reversing the motor in play (an edit applied in place) swings it back to the other limit.
		door.GetComponent<HingeJointComponent>().MotorTargetVelocity = -90.0f;
		world.Step(150);
		state = world.GetPhysics().GetJointState(door, JointType::Hinge);
		REQUIRE(state.has_value());
		CHECK(std::abs(state->Angle) < 1.5f);
		CHECK(state->Torque > 0.0f);
	}

	TEST_CASE("Joints: a pendulum swings with the period of 2 pi sqrt(L / g)")
	{
		PhysicsTestWorld world;
		// A small ball 1 m below a point joint to the world, released 10 degrees out.
		constexpr float Length = 1.0f;
		const float angle = glm::radians(10.0f);
		const glm::vec3 pivot(0.0f, 2.0f, 0.0f);
		const glm::vec3 start = pivot + glm::vec3(std::sin(angle), -std::cos(angle), 0.0f) * Length;
		Entity ball = world.CreateDynamicSphere("Ball", start, 0.02f, 7200);
		NoDamping(ball);
		PointJointComponent& joint = ball.AddComponent<PointJointComponent>();
		joint.Anchor = pivot - start;
		world.Start();

		std::vector<float> crossings;
		float previous = world.GetBodyPosition(ball).x;
		for (int step = 1; step <= 60 * 7 && crossings.size() < 4; step++)
		{
			world.Step(1);
			const float x = world.GetBodyPosition(ball).x;
			// Downward crossings of x = 0 (moving to negative x), interpolated inside the step.
			if (previous > 0.0f && x <= 0.0f)
				crossings.push_back((static_cast<float>(step) - x / (x - previous)) * Step);
			previous = x;
		}
		REQUIRE(crossings.size() >= 3);
		const float measured = (crossings.back() - crossings.front()) / static_cast<float>(crossings.size() - 1);
		const float expected = 2.0f * glm::pi<float>() * std::sqrt(Length / 9.81f);
		CHECK(measured == doctest::Approx(expected).epsilon(0.02));
		// The rod keeps its length.
		CHECK(Distance(world.GetBodyPosition(ball), pivot) == doctest::Approx(Length).epsilon(0.01));
	}

	TEST_CASE("Joints: a chain of point joints hangs from the world and keeps its links together")
	{
		PhysicsTestWorld world;
		constexpr int Links = 6;
		constexpr float Spacing = 0.5f;
		std::vector<Entity> links;
		for (int i = 0; i < Links; i++)
		{
			// Laid out horizontally: the chain falls and swings down.
			Entity link = world.CreateDynamicBox(fmt::format("Link{}", i), glm::vec3(Spacing * static_cast<float>(i + 1), 5.0f, 0.0f), glm::vec3(0.3f, 0.1f, 0.1f), 7300 + static_cast<uint64_t>(i));
			link.GetComponent<RigidbodyComponent>().Interpolate = false;
			PointJointComponent& joint = link.AddComponent<PointJointComponent>();
			joint.Anchor = glm::vec3(-Spacing, 0.0f, 0.0f);
			if (i > 0)
				joint.ConnectedBody = links.back().GetUUID();
			links.push_back(link);
		}
		world.Start();
		world.Step(360);
		REQUIRE(world.GetPhysics().GetJointCount() == Links);
		const glm::vec3 top(0.0f, 5.0f, 0.0f);
		CHECK(Distance(world.GetBodyPosition(links[0]), top) == doctest::Approx(Spacing).epsilon(0.03));
		for (int i = 1; i < Links; i++)
		{
			INFO("link " << i);
			CHECK(Distance(world.GetBodyPosition(links[static_cast<size_t>(i)]), world.GetBodyPosition(links[static_cast<size_t>(i - 1)])) == doctest::Approx(Spacing).epsilon(0.05));
		}
		// It hangs: the last link is well below the anchor.
		CHECK(world.GetBodyPosition(links.back()).y < 5.0f - 2.0f);
	}

	TEST_CASE("Joints: a joint past its break force breaks, reports OnJointBreak and loses its component")
	{
		PhysicsTestWorld world;
		BreakRecorder recorder;
		// 10 kg hang from the world: about 98 N. The weak joint breaks, the strong one holds.
		Entity weak = world.CreateDynamicBox("Weak", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(0.5f), 7400);
		Entity strong = world.CreateDynamicBox("Strong", glm::vec3(2.0f, 3.0f, 0.0f), glm::vec3(0.5f), 7401);
		for (Entity entity : { weak, strong })
		{
			entity.GetComponent<RigidbodyComponent>().Mass = 10.0f;
			entity.GetComponent<RigidbodyComponent>().Interpolate = false;
		}
		weak.AddComponent<FixedJointComponent>().BreakForce = 50.0f;
		FixedJointComponent& holding = strong.AddComponent<FixedJointComponent>();
		holding.BreakForce = 500.0f;
		holding.BreakTorque = 500.0f;
		world.Start();
		world.GetPhysics().AddContactHandler(recorder);
		world.Step(3);
		REQUIRE(recorder.Breaks.size() == 1);
		const JointBreakEvent& event = recorder.Breaks[0];
		CHECK(event.JointEntity == weak);
		CHECK(event.Type == JointType::Fixed);
		CHECK_FALSE(event.ConnectedEntity);
		CHECK(event.Force > 50.0f);
		CHECK_FALSE(weak.HasComponent<FixedJointComponent>());
		CHECK(strong.HasComponent<FixedJointComponent>());
		world.Step(30);
		CHECK(world.GetBodyPosition(weak).y < 2.5f);
		CHECK(world.GetBodyPosition(strong).y == doctest::Approx(3.0f).epsilon(0.01));
		const std::optional<JointState> state = world.GetPhysics().GetJointState(strong, JointType::Fixed);
		REQUIRE(state.has_value());
		CHECK(state->Force == doctest::Approx(98.1f).epsilon(0.05));
		CHECK(recorder.Breaks.size() == 1);
		world.GetPhysics().RemoveContactHandler(recorder);
	}

	TEST_CASE("Joints: a joint past its break torque breaks even when its force holds")
	{
		PhysicsTestWorld world;
		BreakRecorder recorder;
		// 10 kg bars 2 m long held at one end: about 98 N and 98 N m about the anchor.
		Entity weak = world.CreateDynamicBox("WeakBar", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(2.0f, 0.2f, 0.2f), 8000);
		Entity strong = world.CreateDynamicBox("StrongBar", glm::vec3(0.0f, 3.0f, 3.0f), glm::vec3(2.0f, 0.2f, 0.2f), 8001);
		for (Entity entity : { weak, strong })
		{
			entity.GetComponent<RigidbodyComponent>().Mass = 10.0f;
			entity.GetComponent<RigidbodyComponent>().Interpolate = false;
			FixedJointComponent& joint = entity.AddComponent<FixedJointComponent>();
			joint.Anchor = glm::vec3(-1.0f, 0.0f, 0.0f);
			joint.BreakForce = 500.0f;
		}
		weak.GetComponent<FixedJointComponent>().BreakTorque = 50.0f;
		strong.GetComponent<FixedJointComponent>().BreakTorque = 500.0f;
		world.Start();
		world.GetPhysics().AddContactHandler(recorder);
		world.Step(3);
		REQUIRE(recorder.Breaks.size() == 1);
		CHECK(recorder.Breaks[0].JointEntity == weak);
		CHECK(recorder.Breaks[0].Torque > 50.0f);
		CHECK(recorder.Breaks[0].Force < 500.0f);
		CHECK_FALSE(weak.HasComponent<FixedJointComponent>());
		world.Step(30);
		const std::optional<JointState> state = world.GetPhysics().GetJointState(strong, JointType::Fixed);
		REQUIRE(state.has_value());
		CHECK(state->Connected);
		CHECK(state->Torque == doctest::Approx(98.1f).epsilon(0.05));
		CHECK(recorder.Breaks.size() == 1);
		world.GetPhysics().RemoveContactHandler(recorder);
	}

	TEST_CASE("Joints: hinge springs settle at their target angle and soft distance limits stretch like springs")
	{
		PhysicsTestWorld world;
		// A wheel on a vertical hinge (gravity does not turn it) with a spring to 45 degrees.
		Entity wheel = world.CreateDynamicBox("Wheel", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(1.0f, 0.2f, 0.2f), 8100);
		wheel.GetComponent<RigidbodyComponent>().Interpolate = false;
		HingeJointComponent& hinge = wheel.AddComponent<HingeJointComponent>();
		hinge.Axis = glm::vec3(0.0f, 1.0f, 0.0f);
		hinge.UseSpring = true;
		hinge.SpringTargetAngle = 45.0f;
		hinge.SpringFrequency = 2.0f;
		hinge.SpringDamping = 1.0f;
		// Two balls 1 m below a world anchor with a 1 m maximum distance: rigid, and soft at 2 Hz, which
		// stretches by g / (2 pi f)^2 = 0.062 m.
		Entity rigid = world.CreateDynamicSphere("RigidRope", glm::vec3(3.0f, 2.0f, 0.0f), 0.05f, 8200);
		Entity soft = world.CreateDynamicSphere("SoftRope", glm::vec3(6.0f, 2.0f, 0.0f), 0.05f, 8201);
		for (Entity ball : { rigid, soft })
		{
			ball.GetComponent<RigidbodyComponent>().Interpolate = false;
			DistanceJointComponent& rope = ball.AddComponent<DistanceJointComponent>();
			rope.ConnectedAnchor = ball.GetComponent<TransformComponent>().Translation + glm::vec3(0.0f, 1.0f, 0.0f);
			rope.MinDistance = 0.0f;
			rope.MaxDistance = 1.0f;
		}
		soft.GetComponent<DistanceJointComponent>().SpringFrequency = 2.0f;
		soft.GetComponent<DistanceJointComponent>().SpringDamping = 1.0f;
		world.Start();
		world.Step(60 * 4);

		const std::optional<JointState> wheelState = world.GetPhysics().GetJointState(wheel, JointType::Hinge);
		REQUIRE(wheelState.has_value());
		CHECK(wheelState->Angle == doctest::Approx(45.0f).epsilon(0.05));
		const std::optional<JointState> rigidState = world.GetPhysics().GetJointState(rigid, JointType::Distance);
		const std::optional<JointState> softState = world.GetPhysics().GetJointState(soft, JointType::Distance);
		REQUIRE(rigidState.has_value());
		REQUIRE(softState.has_value());
		CHECK(rigidState->Position == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(softState->Position == doctest::Approx(1.062f).epsilon(0.02));
	}

	TEST_CASE("Joints: constraints follow rebuilt bodies, activation, removal and destroyed entities")
	{
		PhysicsTestWorld world;
		Entity base = world.CreateDynamicBox("Base", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(1.0f), 7500);
		base.GetComponent<RigidbodyComponent>().IsKinematic = true;
		Entity arm = world.CreateDynamicBox("Arm", glm::vec3(1.0f, 3.0f, 0.0f), glm::vec3(1.0f, 0.2f, 0.2f), 7501);
		arm.GetComponent<RigidbodyComponent>().Interpolate = false;
		HingeJointComponent& hinge = arm.AddComponent<HingeJointComponent>();
		hinge.ConnectedBody = base.GetUUID();
		hinge.Anchor = glm::vec3(-0.5f, 0.0f, 0.0f);
		hinge.Axis = glm::vec3(0.0f, 0.0f, 1.0f);
		world.Start();
		world.Step(30);
		PhysicsScene& physics = world.GetPhysics();
		REQUIRE(physics.GetJointCount() == 1);
		const auto hingeGap = [&]() {
			// The arm's hinge point (its local x = -0.5) stays at the base's local x = +0.5.
			const glm::vec3 armPosition = world.GetBodyPosition(arm);
			const glm::quat armRotation = physics.GetBodyInfo(arm)->Rotation;
			return Distance(armPosition + armRotation * glm::vec3(-0.5f, 0.0f, 0.0f), world.GetBodyPosition(base) + glm::vec3(0.5f, 0.0f, 0.0f));
		};
		CHECK(hingeGap() < 0.01f);
		const float angleBefore = physics.GetJointState(arm, JointType::Hinge)->Angle;
		CHECK(angleBefore < -10.0f);

		// A collider edit rebuilds the arm's body: the joint comes back with the same frames (no jump in angle).
		arm.GetComponent<BoxColliderComponent>().Size = glm::vec3(1.0f, 0.25f, 0.25f);
		world.Step(1);
		CHECK(physics.GetJointCount() == 1);
		CHECK(std::abs(physics.GetJointState(arm, JointType::Hinge)->Angle - angleBefore) < 5.0f);
		CHECK(hingeGap() < 0.02f);

		// Deactivated: no body, no constraint; active again: back.
		arm.SetActive(false);
		world.Step(1);
		CHECK(physics.GetJointCount() == 0);
		CHECK_FALSE(physics.GetJointState(arm, JointType::Hinge)->Connected);
		arm.SetActive(true);
		world.Step(1);
		CHECK(physics.GetJointCount() == 1);

		// An anchor edited while the joint is paused re-anchors it where the arm is when it comes back.
		arm.SetActive(false);
		world.Step(1);
		arm.GetComponent<HingeJointComponent>().Anchor = glm::vec3(-0.4f, 0.0f, 0.0f);
		arm.SetActive(true);
		world.Step(1);
		const auto pivot = [&]() {
			return world.GetBodyPosition(arm) + physics.GetBodyInfo(arm)->Rotation * glm::vec3(-0.4f, 0.0f, 0.0f);
		};
		const glm::vec3 reanchored = pivot();
		world.Step(30);
		CHECK(Distance(pivot(), reanchored) < 0.02f);

		// The connected entity destroyed: the joint holds on to the world (with one warning).
		PhysicsLogCapture log;
		world.GetScene().DestroyEntity(base);
		world.Step(2);
		CHECK(physics.GetJointCount() == 1);
		CHECK(log.Count(LogLevel::Warning, "which does not exist") == 1);
		const glm::vec3 held = world.GetBodyPosition(arm);
		world.Step(60);
		CHECK(Distance(world.GetBodyPosition(arm), held) < 0.5f);

		// Removing the component removes the constraint; destroying the entity too.
		arm.RemoveComponent<HingeJointComponent>();
		world.Step(1);
		CHECK(physics.GetJointCount() == 0);
		CHECK_FALSE(physics.GetJointState(arm, JointType::Hinge).has_value());
		arm.AddComponent<PointJointComponent>();
		world.Step(1);
		CHECK(physics.GetJointCount() == 1);
		world.GetScene().DestroyEntity(arm);
		world.Step(1);
		CHECK(physics.GetJointCount() == 0);
		world.Stop();
	}

	TEST_CASE("Joints: joined bodies collide only with EnableCollision")
	{
		for (const bool enable : { false, true })
		{
			CAPTURE(enable);
			PhysicsTestWorld world;
			// Two boxes that overlap by 0.2 m, joined by a point joint between them.
			Entity a = world.CreateDynamicBox("A", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(1.0f), 7600);
			Entity b = world.CreateDynamicBox("B", glm::vec3(0.8f, 3.0f, 0.0f), glm::vec3(1.0f), 7601);
			for (Entity entity : { a, b })
				entity.GetComponent<RigidbodyComponent>().UseGravity = false;
			PointJointComponent& joint = b.AddComponent<PointJointComponent>();
			joint.ConnectedBody = a.GetUUID();
			joint.Anchor = glm::vec3(-0.4f, 0.0f, 0.0f);
			joint.EnableCollision = enable;
			world.Start();
			world.Step(10);
			CHECK((world.GetEvents().Count(false, ContactPhase::Enter, "A", "B") > 0) == enable);
		}
	}

	TEST_CASE("Joints: EnableCollision changed in play keeps the joint where it is (regression)")
	{
		// It used to re-anchor the joint at the current poses: a hinge's angle jumped back to zero.
		PhysicsTestWorld world;
		Entity base = world.CreateDynamicBox("Base", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(1.0f), 7650);
		base.GetComponent<RigidbodyComponent>().IsKinematic = true;
		Entity arm = world.CreateDynamicBox("Arm", glm::vec3(1.0f, 3.0f, 0.0f), glm::vec3(1.0f, 0.2f, 0.2f), 7651);
		arm.GetComponent<RigidbodyComponent>().Interpolate = false;
		HingeJointComponent& hinge = arm.AddComponent<HingeJointComponent>();
		hinge.ConnectedBody = base.GetUUID();
		hinge.Anchor = glm::vec3(-0.5f, 0.0f, 0.0f);
		hinge.Axis = glm::vec3(0.0f, 0.0f, 1.0f);
		world.Start();
		world.Step(30);
		PhysicsScene& physics = world.GetPhysics();
		const float angleBefore = physics.GetJointState(arm, JointType::Hinge)->Angle;
		REQUIRE(angleBefore < -10.0f);
		for (const bool enable : { true, false })
		{
			CAPTURE(enable);
			const float angle = physics.GetJointState(arm, JointType::Hinge)->Angle;
			arm.GetComponent<HingeJointComponent>().EnableCollision = enable;
			world.Step(1);
			REQUIRE(physics.GetJointCount() == 1);
			CHECK(std::abs(physics.GetJointState(arm, JointType::Hinge)->Angle - angle) < 5.0f);
		}
	}

	TEST_CASE("Joints: slider limits and motors, rope distances and swing twist cones hold")
	{
		PhysicsTestWorld world;
		// A slider driven along +X stops at its 1 m limit.
		Entity drawer = world.CreateDynamicBox("Drawer", glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.5f), 7700);
		drawer.GetComponent<RigidbodyComponent>().Interpolate = false;
		SliderJointComponent& slider = drawer.AddComponent<SliderJointComponent>();
		slider.UseLimits = true;
		slider.MinDistance = 0.0f;
		slider.MaxDistance = 1.0f;
		slider.UseMotor = true;
		slider.MotorTargetVelocity = 2.0f;
		// A ball on a 1 m rope (MaxDistance from the start), pushed outwards.
		Entity ball = world.CreateDynamicSphere("Ball", glm::vec3(5.0f, 4.0f, 0.0f), 0.1f, 7701);
		ball.GetComponent<RigidbodyComponent>().Interpolate = false;
		DistanceJointComponent& rope = ball.AddComponent<DistanceJointComponent>();
		CHECK_FALSE(rope.AutoConfigureConnectedAnchor);
		rope.ConnectedAnchor = glm::vec3(5.0f, 5.0f, 0.0f);
		// A limb hanging sideways from a swing twist joint with a 30 degree cone falls only 30 degrees.
		Entity limb = world.CreateDynamicBox("Limb", glm::vec3(10.5f, 5.0f, 0.0f), glm::vec3(1.0f, 0.2f, 0.2f), 7702);
		limb.GetComponent<RigidbodyComponent>().Interpolate = false;
		SwingTwistJointComponent& shoulder = limb.AddComponent<SwingTwistJointComponent>();
		shoulder.Anchor = glm::vec3(-0.5f, 0.0f, 0.0f);
		shoulder.TwistAxis = glm::vec3(1.0f, 0.0f, 0.0f);
		shoulder.SwingAxis = glm::vec3(0.0f, 1.0f, 0.0f);
		shoulder.NormalConeAngle = 30.0f;
		shoulder.PlaneConeAngle = 30.0f;
		world.Start();
		world.Step(1);
		world.GetPhysics().SetLinearVelocity(ball, glm::vec3(5.0f, 0.0f, 0.0f));
		float maximumRope = 0.0f;
		for (int i = 0; i < 180; i++)
		{
			world.Step(1);
			maximumRope = std::max(maximumRope, world.GetPhysics().GetJointState(ball, JointType::Distance)->Position);
		}
		CHECK(world.GetPhysics().GetJointState(drawer, JointType::Slider)->Position == doctest::Approx(1.0f).epsilon(0.02));
		CHECK(world.GetBodyPosition(drawer).x == doctest::Approx(1.0f).epsilon(0.02));
		CHECK(world.GetBodyPosition(drawer).y == doctest::Approx(5.0f).epsilon(0.01));
		CHECK(maximumRope < 1.02f);
		// The limb's axis leans at most 30 degrees from horizontal.
		const glm::vec3 axis = world.GetPhysics().GetBodyInfo(limb)->Rotation * glm::vec3(1.0f, 0.0f, 0.0f);
		const float lean = glm::degrees(std::asin(std::clamp(-axis.y, -1.0f, 1.0f)));
		CHECK(lean == doctest::Approx(30.0f).epsilon(0.1));
	}

	TEST_CASE("Joints: swing twist ranges above zero and raised limits never trip Jolt's assertions (regression)")
	{
		// Jolt asserts min <= max after each twist setter; PhysicsTestWorld fails the test on any assertion.
		PhysicsTestWorld world;
		Entity limb = world.CreateDynamicBox("Limb", glm::vec3(0.5f, 5.0f, 0.0f), glm::vec3(1.0f, 0.2f, 0.2f), 8300);
		limb.GetComponent<RigidbodyComponent>().Interpolate = false;
		SwingTwistJointComponent& joint = limb.AddComponent<SwingTwistJointComponent>();
		joint.Anchor = glm::vec3(-0.5f, 0.0f, 0.0f);
		joint.TwistMinAngle = 10.0f;
		joint.TwistMaxAngle = 60.0f;
		world.Start();
		world.Step(5);
		CHECK(world.GetPhysics().GetJointState(limb, JointType::SwingTwist)->Connected);
		// Both limits raised past the old maximum, then both lowered past the old minimum (edits in place).
		joint.TwistMinAngle = 70.0f;
		joint.TwistMaxAngle = 90.0f;
		world.Step(5);
		joint.TwistMinAngle = -90.0f;
		joint.TwistMaxAngle = -70.0f;
		world.Step(5);
		CHECK(world.GetPhysics().GetJointState(limb, JointType::SwingTwist)->Connected);
	}

	TEST_CASE("Joints: joints without bodies, connected to themselves or with invalid values are reported, never simulated")
	{
		PhysicsTestWorld world;
		PhysicsLogCapture log;
		Entity loose = world.CreateStaticBox("Loose", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f), 7800);
		loose.AddComponent<HingeJointComponent>();
		Entity self = world.CreateDynamicBox("Self", glm::vec3(3.0f, 1.0f, 0.0f), glm::vec3(1.0f), 7801);
		self.AddComponent<PointJointComponent>().ConnectedBody = self.GetUUID();
		Entity broken = world.CreateDynamicBox("Broken", glm::vec3(6.0f, 1.0f, 0.0f), glm::vec3(1.0f), 7802);
		// Written past reflection's checks: a component struct is plain data.
		broken.AddComponent<HingeJointComponent>().Axis = glm::vec3(std::numeric_limits<float>::quiet_NaN());
		Entity reversed = world.CreateDynamicBox("Reversed", glm::vec3(9.0f, 1.0f, 0.0f), glm::vec3(1.0f), 7803);
		DistanceJointComponent& distance = reversed.AddComponent<DistanceJointComponent>();
		distance.MinDistance = 2.0f;
		distance.MaxDistance = 1.0f;
		// The warning names the value that is not finite.
		Entity limit = world.CreateDynamicBox("Limit", glm::vec3(12.0f, 1.0f, 0.0f), glm::vec3(1.0f), 7804);
		limit.AddComponent<HingeJointComponent>().MaxAngle = std::numeric_limits<float>::infinity();
		// Connected to an active entity without a body: reported (regression: it paused silently). Connected
		// to an inactive entity: paused without a warning, like the entity itself.
		Entity bodiless = world.CreateEntity("Bodiless", glm::vec3(15.0f, 3.0f, 0.0f), 7805);
		Entity hanging = world.CreateDynamicBox("Hanging", glm::vec3(15.0f, 1.0f, 0.0f), glm::vec3(1.0f), 7806);
		hanging.AddComponent<PointJointComponent>().ConnectedBody = bodiless.GetUUID();
		Entity sleeping = world.CreateDynamicBox("Sleeping", glm::vec3(18.0f, 3.0f, 0.0f), glm::vec3(1.0f), 7807);
		sleeping.SetActive(false);
		Entity waiting = world.CreateDynamicBox("Waiting", glm::vec3(18.0f, 1.0f, 0.0f), glm::vec3(1.0f), 7808);
		waiting.AddComponent<PointJointComponent>().ConnectedBody = sleeping.GetUUID();
		world.Start();
		world.Step(5);
		CHECK(world.GetPhysics().GetJointCount() == 0);
		CHECK(log.Count(LogLevel::Warning, "needs a Rigidbody on the same entity") == 1);
		CHECK(log.Count(LogLevel::Warning, "connected to its own body") == 1);
		CHECK(log.Count(LogLevel::Warning, "Axis must be a finite, non-zero vector") == 1);
		CHECK(log.Count(LogLevel::Warning, "MinDistance (2) is greater than MaxDistance (1)") == 1);
		CHECK(log.Count(LogLevel::Warning, "MaxAngle is not finite") == 1);
		CHECK(log.Count(LogLevel::Warning, "connected to 'Bodiless', which has no body of its own") == 1);
		CHECK(log.Count(LogLevel::Warning, "'Sleeping'") == 0);
		CHECK_FALSE(world.GetPhysics().GetJointState(hanging, JointType::Point)->Connected);
		// The inactive entity enabled again: the waiting joint connects.
		sleeping.SetActive(true);
		world.Step(1);
		CHECK(world.GetPhysics().GetJointState(waiting, JointType::Point)->Connected);
		CHECK(world.GetPhysics().GetJointCount() == 1);
		waiting.RemoveComponent<PointJointComponent>();
		// Fixed: simulated from the next step.
		broken.GetComponent<HingeJointComponent>().Axis = glm::vec3(0.0f, 0.0f, 1.0f);
		world.Step(1);
		CHECK(world.GetPhysics().GetJointCount() == 1);

		// Methods report through reflection, errors included.
		const ComponentInfo* hingeInfo = ComponentRegistry::Find("HingeJoint");
		REQUIRE(hingeInfo);
		Result<Value> connected = hingeInfo->FindMethod("IsConnected")->Invoke(world.GetScene(), broken.GetHandle(), {});
		REQUIRE(connected.IsOk());
		CHECK(connected->GetBool());
		Result<Value> angle = hingeInfo->FindMethod("GetAngle")->Invoke(world.GetScene(), broken.GetHandle(), {});
		REQUIRE(angle.IsOk());
		const Value extra = Value::Int(1);
		CHECK(hingeInfo->FindMethod("GetForce")->Invoke(world.GetScene(), broken.GetHandle(), std::span<const Value>(&extra, 1)).IsError());
		Result<Value> missing = hingeInfo->FindMethod("GetTorque")->Invoke(world.GetScene(), self.GetHandle(), {});
		REQUIRE(missing.IsError());
		CHECK(missing.GetError().find("has no HingeJoint") != std::string::npos);
	}

	TEST_CASE("Joints: chains simulate the same with and without worker threads")
	{
		std::vector<glm::vec3> single;
		std::vector<glm::vec3> threaded;
		{
			ScopedPhysicsWorkers workers(0);
			single = SimulateChain(240);
		}
		{
			ScopedPhysicsWorkers workers(4);
			threaded = SimulateChain(240);
		}
		REQUIRE(single.size() == threaded.size());
		for (size_t i = 0; i < single.size(); i++)
		{
			INFO("link " << i);
			const bool equal = single[i] == threaded[i];
			CHECK(equal);
		}
	}

	TEST_CASE("Joints: gizmos show anchors, axes, hinge limits and connected anchors")
	{
		Scene scene("Gizmos");
		Entity frame = scene.CreateEntity("Frame");
		frame.GetTransform().Translation = glm::vec3(0.0f, 2.0f, 0.0f);
		Entity door = scene.CreateEntity("Door");
		door.GetTransform().Translation = glm::vec3(1.0f, 2.0f, 0.0f);
		HingeJointComponent& hinge = door.AddComponent<HingeJointComponent>();
		hinge.Anchor = glm::vec3(-0.5f, 0.0f, 0.0f);
		hinge.Axis = glm::vec3(0.0f, 1.0f, 0.0f);
		scene.UpdateWorldTransforms();

		JointWireframes wireframes;
		AppendJointWireframes(door, wireframes);
		// A cross (3 lines) and the axis.
		REQUIRE(wireframes.Lines.size() == 4);
		const glm::vec3 anchor(0.5f, 2.0f, 0.0f);
		CHECK(Distance((wireframes.Lines[0].Start + wireframes.Lines[0].End) * 0.5f, anchor) < 1.0e-5f);
		CHECK(Distance(glm::normalize(wireframes.Lines[3].End - wireframes.Lines[3].Start), glm::vec3(0.0f, 1.0f, 0.0f)) < 1.0e-5f);

		// Limits add an arc; a connected anchor somewhere else adds its cross and a link.
		hinge.UseLimits = true;
		DistanceJointComponent& rope = door.AddComponent<DistanceJointComponent>();
		rope.ConnectedBody = frame.GetUUID();
		wireframes.Clear();
		AppendJointWireframes(door, wireframes);
		CHECK(wireframes.Lines.size() > 4 + 16 + 3);
		CHECK(Distance(wireframes.Lines.back().End, glm::vec3(0.0f, 2.0f, 0.0f)) < 1.0e-5f);

		// Inactive entities draw nothing; a NaN axis draws no axis.
		wireframes.Clear();
		door.SetActive(false);
		AppendSceneJointWireframes(scene, wireframes);
		CHECK(wireframes.Lines.empty());
		door.SetActive(true);
		door.RemoveComponent<DistanceJointComponent>();
		hinge.UseLimits = false;
		hinge.Axis = glm::vec3(std::numeric_limits<float>::quiet_NaN());
		AppendSceneJointWireframes(scene, wireframes);
		CHECK(wireframes.Lines.size() == 3);
		// The same JointWireframes again next frame: the scratch is reused, the result the same.
		const size_t scratch = wireframes.Entities.capacity();
		CHECK(scratch > 0);
		wireframes.Clear();
		AppendSceneJointWireframes(scene, wireframes);
		CHECK(wireframes.Lines.size() == 3);
		CHECK(wireframes.Entities.capacity() == scratch);
	}
}
