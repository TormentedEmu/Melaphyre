#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr float Gravity = 9.81f;

	// Moves like a typical character script: horizontal velocity plus accumulated gravity.
	struct Walker
	{
		PhysicsScene& Physics;
		Entity Character;
		float VerticalSpeed = 0.0f;

		CollisionFlags Move(const glm::vec3& horizontalVelocity)
		{
			VerticalSpeed = Physics.IsCharacterGrounded(Character) ? -1.0f : VerticalSpeed - Gravity * FixedStep;
			const glm::vec3 motion = (horizontalVelocity + glm::vec3(0.0f, VerticalSpeed, 0.0f)) * FixedStep;
			return Physics.MoveCharacter(Character, motion, FixedStep);
		}
	};

	Entity CreateCharacter(PhysicsTestWorld& world, const glm::vec3& position, uint64_t uuid = 0)
	{
		Entity character = world.CreateEntity("Character", position, uuid);
		CharacterControllerComponent& controller = character.AddComponent<CharacterControllerComponent>();
		controller.Height = 2.0f;
		controller.Radius = 0.5f;
		controller.StepHeight = 0.3f;
		controller.SlopeLimit = 45.0f;
		return character;
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("Character: lands, becomes grounded and slides along walls")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f));
		world.CreateStaticBox("Wall", glm::vec3(3.0f, 2.0f, 0.0f), glm::vec3(1.0f, 4.0f, 20.0f));
		Entity character = CreateCharacter(world, glm::vec3(0.0f, 3.0f, 0.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		REQUIRE(physics.GetBodyInfo(character)->Type == PhysicsBodyType::Character);
		CHECK_FALSE(physics.IsCharacterGrounded(character));

		Walker walker{ physics, character };
		CollisionFlags flags = CollisionFlags::None;
		for (int i = 0; i < 90; i++)
			flags = walker.Move(glm::vec3(0.0f));
		CHECK(physics.IsCharacterGrounded(character));
		CHECK(HasFlag(flags, CollisionFlags::Below));
		// The capsule (2 m tall, centered on the entity) stands on the ground.
		CHECK(character.GetTransform().Translation.y == doctest::Approx(1.0f).epsilon(0.03));

		// Walking diagonally into the wall: stopped in X, sliding along Z.
		for (int i = 0; i < 90; i++)
			flags = walker.Move(glm::vec3(4.0f, 0.0f, 4.0f));
		const glm::vec3 position = character.GetTransform().Translation;
		CHECK(position.x < 2.0f);
		CHECK(position.x > 1.9f);
		CHECK(position.z > 4.0f);
		CHECK(HasFlag(flags, CollisionFlags::Sides));
		CHECK(physics.GetCharacterVelocity(character).z == doctest::Approx(4.0f).epsilon(0.05));
		CHECK(physics.IsCharacterGrounded(character));
	}

	TEST_CASE("Character: climbs steps up to its step height")
	{
		auto climb = [](float stepHeight) {
			PhysicsTestWorld world;
			world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f));
			world.CreateStaticBox("Step", glm::vec3(5.0f, 0.5f * stepHeight, 0.0f), glm::vec3(4.0f, stepHeight, 4.0f));
			Entity character = CreateCharacter(world, glm::vec3(0.0f, 1.1f, 0.0f));
			world.Start();
			Walker walker{ world.GetPhysics(), character };
			for (int i = 0; i < 30; i++)
				walker.Move(glm::vec3(0.0f));
			for (int i = 0; i < 120; i++)
				walker.Move(glm::vec3(3.0f, 0.0f, 0.0f));
			return character.GetTransform().Translation;
		};

		const glm::vec3 low = climb(0.25f);
		CHECK(low.x > 4.0f);
		CHECK(low.y == doctest::Approx(1.25f).epsilon(0.03));
		const glm::vec3 high = climb(0.5f);
		CHECK(high.x < 3.0f);
		CHECK(high.y == doctest::Approx(1.0f).epsilon(0.03));
	}

	TEST_CASE("Character: slopes steeper than the slope limit are not ground")
	{
		auto standOn = [](float degrees) {
			PhysicsTestWorld world;
			Entity ramp = world.CreateStaticBox("Ramp", glm::vec3(0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
			ramp.GetTransform().SetRotation(glm::angleAxis(glm::radians(degrees), glm::vec3(0.0f, 0.0f, 1.0f)));
			Entity character = CreateCharacter(world, glm::vec3(0.0f, 3.0f, 0.0f));
			world.Start();
			Walker walker{ world.GetPhysics(), character };
			for (int i = 0; i < 60; i++)
				walker.Move(glm::vec3(0.0f));
			return world.GetPhysics().IsCharacterGrounded(character);
		};

		CHECK(standOn(20.0f));
		CHECK_FALSE(standOn(60.0f));
	}

	TEST_CASE("Character: pushes bodies, enters triggers once, is seen by queries")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f), 100);
		Entity crate = world.CreateDynamicBox("Crate", glm::vec3(2.0f, 0.5f, 0.0f), glm::vec3(1.0f), 200);
		crate.GetComponent<RigidbodyComponent>().Mass = 5.0f;
		Entity zone = world.CreateStaticBox("Zone", glm::vec3(0.0f, 1.0f, 6.0f), glm::vec3(10.0f, 2.0f, 2.0f), 300);
		zone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity character = CreateCharacter(world, glm::vec3(0.0f, 1.05f, 0.0f), 400);
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		Walker walker{ physics, character };

		RaycastHit hit;
		REQUIRE(physics.Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, hit));
		CHECK(hit.HitEntity == character);

		// Characters move in their scripts' updates; the physics step reports what their bodies touch.
		for (int i = 0; i < 60; i++)
		{
			walker.Move(glm::vec3(2.0f, 0.0f, 0.0f));
			world.Step();
		}
		CHECK(world.GetBodyPosition(crate).x > 2.5f);

		for (int i = 0; i < 120; i++)
		{
			walker.Move(glm::vec3(0.0f, 0.0f, 4.0f));
			world.Step();
		}
		RecordingHandler& events = world.GetEvents();
		CHECK(events.Count(true, ContactPhase::Enter, "Zone", "Character") == 1);
		CHECK(events.Count(true, ContactPhase::Exit, "Zone", "Character") == 1);
	}

	TEST_CASE("Character: teleports with its transform and rebuilds on scale changes")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f));
		Entity character = CreateCharacter(world, glm::vec3(0.0f, 1.1f, 0.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		Walker walker{ physics, character };
		for (int i = 0; i < 30; i++)
			walker.Move(glm::vec3(0.0f));

		character.GetTransform().Translation = glm::vec3(10.0f, 1.1f, 0.0f);
		walker.Move(glm::vec3(0.0f));
		CHECK(character.GetTransform().Translation.x == doctest::Approx(10.0f));
		RaycastHit hit;
		world.Step();
		REQUIRE(physics.Raycast(glm::vec3(10.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, hit));
		CHECK(hit.HitEntity == character);

		character.GetTransform().Scale = glm::vec3(1.0f, 2.0f, 1.0f);
		world.Step();
		for (int i = 0; i < 60; i++)
			walker.Move(glm::vec3(0.0f));
		// 4 m tall now: the center stands 2 m above the ground.
		CHECK(character.GetTransform().Translation.y == doctest::Approx(2.0f).epsilon(0.03));
	}
}
