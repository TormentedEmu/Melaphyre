#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

#include <algorithm>
#include <cmath>
#include <limits>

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

	// A platform moved by scripts (MovePosition, MoveRotation or its transform).
	Entity CreatePlatform(PhysicsTestWorld& world, const glm::vec3& position, const glm::vec3& size, bool interpolate = true)
	{
		Entity platform = world.CreateStaticBox("Platform", position, size);
		RigidbodyComponent& body = platform.AddComponent<RigidbodyComponent>();
		body.IsKinematic = true;
		body.Interpolate = interpolate;
		return platform;
	}

	// One frame: a physics step, then the character's move.
	CollisionFlags Frame(PhysicsTestWorld& world, Walker& walker, const glm::vec3& velocity = glm::vec3(0.0f))
	{
		world.Step();
		return walker.Move(velocity);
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

	TEST_CASE("Character: rides a platform and walks on it")
	{
		for (bool interpolate : { true, false })
		{
			CAPTURE(interpolate);
			PhysicsTestWorld world;
			Entity platform = CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(8.0f, 1.0f, 8.0f), interpolate);
			Entity character = CreateCharacter(world, glm::vec3(1.0f, 1.05f, 0.0f));
			world.Start();
			PhysicsScene& physics = world.GetPhysics();
			Walker walker{ physics, character };
			for (int i = 0; i < 30; i++)
				Frame(world, walker);
			REQUIRE(physics.IsCharacterGrounded(character));

			constexpr float Speed = 2.0f;
			float x = 0.0f;
			bool grounded = true;
			for (int i = 0; i < 240; i++)
			{
				x += Speed * FixedStep;
				physics.MovePosition(platform, glm::vec3(x, -0.5f, 0.0f));
				Frame(world, walker);
				grounded = grounded && physics.IsCharacterGrounded(character);
			}
			CHECK(grounded);
			CHECK(world.GetTransformPosition(platform).x > 7.9f);
			CHECK(world.GetTransformPosition(character).x - world.GetTransformPosition(platform).x == doctest::Approx(1.0f).epsilon(0.04));
			// Standing still on it, the character has no speed of its own.
			CHECK(glm::length(physics.GetCharacterVelocity(character)) < 0.05f);
			CHECK(physics.GetCharacterGroundVelocity(character).x == doctest::Approx(Speed).epsilon(0.02));

			for (int i = 0; i < 60; i++)
			{
				x += Speed * FixedStep;
				physics.MovePosition(platform, glm::vec3(x, -0.5f, 0.0f));
				Frame(world, walker, glm::vec3(1.0f, 0.0f, 1.0f));
			}
			CHECK(world.GetTransformPosition(character).x - world.GetTransformPosition(platform).x == doctest::Approx(2.0f).epsilon(0.04));
			CHECK(world.GetTransformPosition(character).z == doctest::Approx(1.0f).epsilon(0.04));
			CHECK(physics.GetCharacterVelocity(character).x == doctest::Approx(1.0f).epsilon(0.05));

			// The platform stops: so does the character.
			for (int i = 0; i < 3; i++)
				Frame(world, walker);
			const float stopped = world.GetTransformPosition(character).x;
			for (int i = 0; i < 10; i++)
				Frame(world, walker);
			CHECK(world.GetTransformPosition(character).x == doctest::Approx(stopped));
			CHECK(physics.GetCharacterGroundVelocity(character) == glm::vec3(0.0f));
		}
	}

	TEST_CASE("Character: two moves in one frame ride the platform once")
	{
		PhysicsTestWorld world;
		Entity platform = CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(8.0f, 1.0f, 8.0f));
		Entity character = CreateCharacter(world, glm::vec3(0.0f, 1.05f, 0.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		Walker walker{ physics, character };
		for (int i = 0; i < 30; i++)
			Frame(world, walker);
		for (int i = 0; i < 60; i++)
		{
			physics.MovePosition(platform, glm::vec3(static_cast<float>(i + 1) * 2.0f * FixedStep, -0.5f, 0.0f));
			Frame(world, walker);
			walker.Move(glm::vec3(0.0f));
		}
		CHECK(std::abs(world.GetTransformPosition(character).x - world.GetTransformPosition(platform).x) < 0.05f);
		CHECK(physics.GetCharacterGroundVelocity(character).x == doctest::Approx(2.0f).epsilon(0.02));
	}

	TEST_CASE("Character: RideMovingGround off leaves the platform to scripts, which can read its velocity")
	{
		PhysicsTestWorld world;
		Entity platform = CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(12.0f, 1.0f, 8.0f));
		Entity character = CreateCharacter(world, glm::vec3(1.0f, 1.05f, 0.0f));
		character.GetComponent<CharacterControllerComponent>().RideMovingGround = false;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		Walker walker{ physics, character };
		for (int i = 0; i < 30; i++)
			Frame(world, walker);
		for (int i = 0; i < 60; i++)
		{
			physics.MovePosition(platform, glm::vec3(static_cast<float>(i + 1) * 2.0f * FixedStep, -0.5f, 0.0f));
			Frame(world, walker);
		}
		CHECK(world.GetTransformPosition(character).x == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(physics.GetCharacterGroundVelocity(character).x == doctest::Approx(2.0f).epsilon(0.02));
	}

	TEST_CASE("Character: rides ground moved by its transform, at any rate, with or without a rigidbody")
	{
		for (bool rigidbody : { true, false })
		{
			CAPTURE(rigidbody);
			PhysicsTestWorld world;
			const glm::vec3 size(8.0f, 1.0f, 8.0f);
			Entity platform = rigidbody ? CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), size) : world.CreateStaticBox("Platform", glm::vec3(0.0f, -0.5f, 0.0f), size);
			Entity character = CreateCharacter(world, glm::vec3(1.0f, 1.05f, 0.0f));
			world.Start();
			Walker walker{ world.GetPhysics(), character };
			for (int i = 0; i < 30; i++)
				Frame(world, walker);
			bool grounded = true;
			for (int i = 0; i < 120; i++)
			{
				// A 30 fps script over a 60 Hz simulation: the body has no velocity in every other step.
				if (i % 2 == 0)
					platform.GetTransform().Translation.x += 4.0f * FixedStep;
				Frame(world, walker);
				grounded = grounded && world.GetPhysics().IsCharacterGrounded(character);
			}
			CHECK(grounded);
			CHECK(world.GetTransformPosition(platform).x == doctest::Approx(4.0f).epsilon(0.01));
			CHECK(world.GetTransformPosition(character).x == doctest::Approx(5.0f).epsilon(0.02));
		}
	}

	TEST_CASE("Character: stays on the ground of a lift, up and down")
	{
		for (bool byTransform : { true, false })
		{
			CAPTURE(byTransform);
			PhysicsTestWorld world;
			Entity lift = CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f));
			Entity character = CreateCharacter(world, glm::vec3(0.0f, 1.05f, 0.0f));
			world.Start();
			PhysicsScene& physics = world.GetPhysics();
			Walker walker{ physics, character };
			for (int i = 0; i < 30; i++)
				Frame(world, walker);
			float y = -0.5f;
			int airborne = 0;
			float furthest = 0.0f;
			for (int i = 0; i < 180; i++)
			{
				y += (i < 60 ? 2.0f : i < 120 ? 0.0f
											  : -2.0f) *
					FixedStep;
				if (byTransform)
					lift.GetTransform().Translation.y = y;
				else
					physics.MovePosition(lift, glm::vec3(0.0f, y, 0.0f));
				Frame(world, walker);
				airborne += physics.IsCharacterGrounded(character) ? 0 : 1;
				furthest = std::max(furthest, std::abs(world.GetTransformPosition(character).y - (y + 1.5f)));
			}
			CHECK(airborne == 0);
			CHECK(furthest < 0.15f);
			CHECK(world.GetTransformPosition(character).y == doctest::Approx(1.0f).epsilon(0.05));
		}
	}

	TEST_CASE("Character: goes around with a turntable and turns with it")
	{
		PhysicsTestWorld world;
		Entity table = CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(8.0f, 1.0f, 8.0f), false);
		Entity character = CreateCharacter(world, glm::vec3(2.0f, 1.05f, 0.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		Walker walker{ physics, character };
		for (int i = 0; i < 30; i++)
			Frame(world, walker);
		for (int i = 0; i < 90; i++)
		{
			physics.MoveRotation(table, glm::angleAxis(glm::radians(static_cast<float>(i + 1)), glm::vec3(0.0f, 1.0f, 0.0f)));
			Frame(world, walker);
		}
		CHECK(physics.IsCharacterGrounded(character));
		const glm::vec3 position = world.GetTransformPosition(character);
		CHECK(std::abs(position.x) < 0.1f);
		CHECK(position.z == doctest::Approx(-2.0f).epsilon(0.05));
		// It faced -Z and faces -X now.
		const glm::vec3 forward = glm::mat3(world.GetScene().GetWorldTransform(character)) * glm::vec3(0.0f, 0.0f, -1.0f);
		CHECK(forward.x == doctest::Approx(-1.0f).epsilon(0.01));
	}

	TEST_CASE("Character: a jump leaves the platform, and a script can keep its velocity")
	{
		PhysicsTestWorld world;
		Entity platform = CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(30.0f, 1.0f, 8.0f));
		Entity character = CreateCharacter(world, glm::vec3(0.0f, 1.05f, 0.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		Walker walker{ physics, character };
		float x = 0.0f;
		auto frame = [&](const glm::vec3& motion) {
			x += 2.0f * FixedStep;
			physics.MovePosition(platform, glm::vec3(x, -0.5f, 0.0f));
			world.Step();
			physics.MoveCharacter(character, motion * FixedStep, FixedStep);
		};
		for (int i = 0; i < 60; i++)
			frame(glm::vec3(0.0f, -2.0f, 0.0f));
		REQUIRE(physics.IsCharacterGrounded(character));
		const glm::vec3 carried = physics.GetCharacterGroundVelocity(character);
		CHECK(carried.x == doctest::Approx(2.0f).epsilon(0.02));

		frame(glm::vec3(0.0f, 5.0f, 0.0f));
		CHECK_FALSE(physics.IsCharacterGrounded(character));
		CHECK(physics.GetCharacterGroundVelocity(character) == glm::vec3(0.0f));
		const float takeoff = world.GetTransformPosition(character).x;
		for (int i = 0; i < 10; i++)
			frame(glm::vec3(0.0f, 5.0f, 0.0f));
		CHECK(world.GetTransformPosition(character).x == doctest::Approx(takeoff));
		// Kept by the script, the velocity lands the character where it took off.
		const float above = world.GetTransformPosition(character).x - world.GetTransformPosition(platform).x;
		for (int i = 0; i < 10; i++)
			frame(glm::vec3(carried.x, 5.0f, 0.0f));
		CHECK(world.GetTransformPosition(character).x - world.GetTransformPosition(platform).x == doctest::Approx(above).epsilon(0.03));
	}

	TEST_CASE("Character: ground that does not carry it: left behind, its parent, another character, gone")
	{
		PhysicsTestWorld world;
		Entity platform = CreatePlatform(world, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(8.0f, 1.0f, 8.0f));
		world.CreateStaticBox("Ground", glm::vec3(50.0f, -0.5f, 0.0f), glm::vec3(8.0f, 1.0f, 8.0f));
		Entity character = CreateCharacter(world, glm::vec3(0.0f, 1.05f, 0.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		Walker walker{ physics, character };
		for (int i = 0; i < 30; i++)
			Frame(world, walker);

		// Respawned elsewhere: the platform's motion stays behind.
		character.GetTransform().Translation = glm::vec3(50.0f, 1.05f, 0.0f);
		platform.GetTransform().Translation.x = 1.0f;
		Frame(world, walker);
		CHECK(world.GetTransformPosition(character).x == doctest::Approx(50.0f));

		// A child of the platform already moves with it: not twice.
		character.GetTransform().Translation = glm::vec3(1.0f, 1.05f, 0.0f);
		for (int i = 0; i < 10; i++)
			Frame(world, walker);
		REQUIRE(world.GetScene().SetParent(character, platform).IsOk());
		for (int i = 0; i < 60; i++)
		{
			platform.GetTransform().Translation.x += 2.0f * FixedStep;
			Frame(world, walker);
		}
		CHECK(world.GetTransformPosition(character).x - world.GetTransformPosition(platform).x == doctest::Approx(0.0f).epsilon(0.05));
		REQUIRE(world.GetScene().SetParent(character, Entity()).IsOk());

		// A transform that is not a number neither carries it nor crashes.
		for (int i = 0; i < 10; i++)
			Frame(world, walker);
		REQUIRE(physics.IsCharacterGrounded(character));
		const float x = platform.GetTransform().Translation.x;
		platform.GetTransform().Translation.x = std::numeric_limits<float>::quiet_NaN();
		Frame(world, walker);
		CHECK(std::isfinite(world.GetTransformPosition(character).x));
		platform.GetTransform().Translation.x = x;
		for (int i = 0; i < 10; i++)
			Frame(world, walker);

		// Destroyed under its feet: it falls.
		world.GetScene().DestroyEntity(platform);
		for (int i = 0; i < 20; i++)
			Frame(world, walker);
		CHECK_FALSE(physics.IsCharacterGrounded(character));
		CHECK(world.GetTransformPosition(character).y < 0.9f);
	}

	TEST_CASE("Character: does not ride another character")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f));
		Entity below = CreateCharacter(world, glm::vec3(0.0f, 1.05f, 0.0f));
		Entity above = CreateCharacter(world, glm::vec3(0.0f, 3.1f, 0.0f));
		world.Start();
		Walker lower{ world.GetPhysics(), below };
		Walker upper{ world.GetPhysics(), above };
		for (int i = 0; i < 30; i++)
		{
			Frame(world, lower);
			upper.Move(glm::vec3(0.0f));
		}
		const float x = world.GetTransformPosition(above).x;
		Frame(world, lower, glm::vec3(2.0f, 0.0f, 0.0f));
		upper.Move(glm::vec3(0.0f));
		CHECK(world.GetTransformPosition(above).x - x < 0.01f);
		CHECK(world.GetPhysics().GetCharacterGroundVelocity(above) == glm::vec3(0.0f));
	}
}
