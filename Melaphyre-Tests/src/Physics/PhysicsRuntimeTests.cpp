#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Physics/PhysicsSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	size_t CountExits(const RecordingHandler& events)
	{
		size_t exits = 0;
		for (const RecordingHandler::Record& record : events.GetRecords())
			exits += record.Phase == ContactPhase::Exit ? 1 : 0;
		return exits;
	}

	// A scene exercising most features; returns every pose of every step and the event log as text.
	std::string RunDeterminismScene()
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f), 1);
		std::vector<Entity> moving;
		uint64_t uuid = 100;
		for (int row = 0; row < 4; row++)
		{
			for (int column = 0; column < 4 - row; column++)
			{
				const glm::vec3 position(static_cast<float>(column) * 1.05f + 0.5f * static_cast<float>(row), 0.5f + static_cast<float>(row) * 1.01f, 0.0f);
				moving.push_back(world.CreateDynamicBox(fmt::format("Stack{}", uuid), position, glm::vec3(1.0f), uuid++));
			}
		}
		Entity ball = world.CreateDynamicSphere("Ball", glm::vec3(-8.0f, 1.5f, 0.0f), 0.5f, 500);
		ball.GetComponent<RigidbodyComponent>().Mass = 5.0f;
		moving.push_back(ball);
		Entity mover = world.CreateDynamicBox("Mover", glm::vec3(0.0f, 0.5f, 5.0f), glm::vec3(1.0f), 600);
		mover.GetComponent<RigidbodyComponent>().IsKinematic = true;
		moving.push_back(mover);
		Entity zone = world.CreateStaticBox("Zone", glm::vec3(4.0f, 1.0f, 0.0f), glm::vec3(2.0f), 700);
		zone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity character = world.CreateEntity("Character", glm::vec3(-4.0f, 1.1f, 5.0f), 800);
		character.AddComponent<CharacterControllerComponent>();
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		physics.SetLinearVelocity(ball, glm::vec3(15.0f, 0.0f, 0.0f));

		std::string text;
		for (int step = 0; step < 300; step++)
		{
			physics.MovePosition(mover, glm::vec3(std::sin(static_cast<float>(step) * 0.05f) * 3.0f, 0.5f, 5.0f));
			physics.MoveCharacter(character, glm::vec3(0.03f, -0.1f, 0.0f), FixedStep);
			world.Step();
			for (Entity entity : moving)
			{
				const std::optional<PhysicsBodyInfo> info = physics.GetBodyInfo(entity);
				const glm::vec3 p = info ? info->Position : glm::vec3(0.0f);
				const glm::quat r = info ? info->Rotation : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
				text += fmt::format("{:.9g} {:.9g} {:.9g} {:.9g} {:.9g} {:.9g} {:.9g};", p.x, p.y, p.z, r.x, r.y, r.z, r.w);
			}
			const glm::vec3 c = character.GetTransform().Translation;
			text += fmt::format("{:.9g} {:.9g} {:.9g}\n", c.x, c.y, c.z);
		}
		for (const std::string& line : world.GetEvents().GetLog())
			text += line + "\n";
		return text;
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("Physics runtime: components added and removed while running")
	{
		PhysicsTestWorld world;
		Entity floor = world.CreateEntity("Floor", glm::vec3(0.0f, -0.5f, 0.0f), 100);
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 0.6f, 0.0f), glm::vec3(1.0f), 200);
		box.GetComponent<RigidbodyComponent>().UseGravity = false;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		CHECK_FALSE(physics.GetBodyInfo(floor).has_value());

		// Added now, simulated from the next step on.
		floor.AddComponent<BoxColliderComponent>().Size = glm::vec3(20.0f, 1.0f, 20.0f);
		CHECK_FALSE(physics.GetBodyInfo(floor).has_value());
		world.Step();
		REQUIRE(physics.GetBodyInfo(floor).has_value());
		box.GetComponent<RigidbodyComponent>().UseGravity = true;
		world.Step(60);
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(0.5f).epsilon(0.02));
		RecordingHandler& events = world.GetEvents();
		CHECK(events.Count(false, ContactPhase::Enter, "Floor", "Box") == 1);

		// Removing the floor's collider removes its body; the box hears the contact end and falls.
		floor.RemoveComponent<BoxColliderComponent>();
		world.Step();
		CHECK_FALSE(physics.GetBodyInfo(floor).has_value());
		CHECK(events.Count(false, ContactPhase::Exit, "Floor", "Box") == 1);
		world.Step(30);
		CHECK(world.GetBodyPosition(box).y < 0.0f);

		// A rigidbody added to a static entity turns it into a dynamic body.
		Entity wall = world.CreateStaticBox("Wall", glm::vec3(10.0f, 0.0f, 0.0f), glm::vec3(1.0f));
		world.Step();
		CHECK(physics.GetBodyInfo(wall)->Type == PhysicsBodyType::Static);
		wall.AddComponent<RigidbodyComponent>();
		world.Step();
		CHECK(physics.GetBodyInfo(wall)->Type == PhysicsBodyType::Dynamic);
		wall.RemoveComponent<RigidbodyComponent>();
		world.Step();
		CHECK(physics.GetBodyInfo(wall)->Type == PhysicsBodyType::Static);

		// A collider moved under a rigidbody joins its body.
		Entity loose = world.CreateStaticBox("Loose", glm::vec3(20.0f, 0.0f, 0.0f), glm::vec3(1.0f));
		Entity holder = world.CreateDynamicBox("Holder", glm::vec3(20.0f, 3.0f, 0.0f), glm::vec3(1.0f));
		world.Step();
		REQUIRE(world.GetScene().SetParent(loose, holder).IsOk());
		world.Step();
		CHECK_FALSE(physics.GetBodyInfo(loose).has_value());
		CHECK(physics.GetBodyInfo(holder)->ColliderCount == 2);
	}

	TEST_CASE("Physics runtime: structural changes come from scene notifications, not polling")
	{
		PhysicsTestWorld world;
		Scene& scene = world.GetScene();
		Entity group = world.CreateEntity("Group", glm::vec3(0.0f, 0.0f, 0.0f), 100);
		Entity first = world.CreateStaticBox("First", glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f), 101);
		Entity second = world.CreateStaticBox("Second", glm::vec3(3.0f, 0.0f, 0.0f), glm::vec3(1.0f), 102);
		REQUIRE(scene.SetParent(first, group).IsOk());
		REQUIRE(scene.SetParent(second, group).IsOk());
		for (int i = 0; i < 50; i++)
			world.CreateStaticBox(fmt::format("Bystander{}", i), glm::vec3(static_cast<float>(i) * 2.0f, 0.0f, 20.0f), glm::vec3(1.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		world.Step();
		// A step without changes looks at no entity, however many have physics components.
		CHECK(physics.GetLastStructureCheckCount() == 0);

		// A direct write of an ancestor's flag: only the two colliders below it are looked at.
		group.GetComponent<EntityInfoComponent>().Active = false;
		world.Step();
		CHECK(physics.GetLastStructureCheckCount() == 2);
		CHECK_FALSE(physics.GetBodyInfo(first).has_value());
		CHECK_FALSE(physics.GetBodyInfo(second).has_value());
		world.Step();
		CHECK(physics.GetLastStructureCheckCount() == 0);
		group.SetActive(true);
		world.Step();
		CHECK(physics.GetLastStructureCheckCount() == 2);
		CHECK(physics.GetBodyInfo(first).has_value());

		// A rigidbody added above colliders takes them into its body.
		group.AddComponent<RigidbodyComponent>().UseGravity = false;
		world.Step();
		CHECK(physics.GetLastStructureCheckCount() == 3);
		CHECK(physics.GetBodyInfo(group)->ColliderCount == 2);
		CHECK_FALSE(physics.GetBodyInfo(first).has_value());

		// Moving a collider out of the body.
		REQUIRE(scene.SetParent(second, Entity()).IsOk());
		world.Step();
		CHECK(physics.GetLastStructureCheckCount() == 1);
		CHECK(physics.GetBodyInfo(group)->ColliderCount == 1);
		CHECK(physics.GetBodyInfo(second)->Type == PhysicsBodyType::Static);

		// Components that bypass the scene (raw registry calls) are found through the registry's signals.
		Entity raw = world.CreateEntity("Raw", glm::vec3(0.0f, 0.0f, -20.0f));
		scene.GetRegistry().emplace<SphereColliderComponent>(raw.GetHandle());
		world.Step();
		CHECK(physics.GetLastStructureCheckCount() == 1);
		CHECK(physics.GetBodyInfo(raw).has_value());
		scene.GetRegistry().remove<SphereColliderComponent>(raw.GetHandle());
		world.Step();
		CHECK_FALSE(physics.GetBodyInfo(raw).has_value());
	}

	TEST_CASE("Physics runtime: removing a body ends only its own contacts")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(80.0f, 1.0f, 80.0f), 1);
		std::vector<Entity> boxes;
		for (int i = 0; i < 30; i++)
			boxes.push_back(world.CreateDynamicBox(fmt::format("Box{}", i), glm::vec3(static_cast<float>(i) * 2.0f - 30.0f, 0.5f, 0.0f), glm::vec3(1.0f), 100 + static_cast<uint64_t>(i)));
		world.Start();
		world.Step(5);
		RecordingHandler& events = world.GetEvents();
		for (int i = 0; i < 30; i++)
			REQUIRE(events.Count(false, ContactPhase::Enter, "Ground", fmt::format("Box{}", i)) == 1);
		events.Clear();

		// The destroyed body's pair ends at once; the other 29 pairs keep touching.
		world.GetScene().DestroyEntity(boxes[7]);
		world.Step();
		CHECK(events.Count(false, ContactPhase::Exit, "Ground", "Box7") == 1);
		CHECK(CountExits(events) == 1);

		// A removed collider (a rebuilt body) and a deactivated body end theirs alone too.
		boxes[3].RemoveComponent<BoxColliderComponent>();
		boxes[4].SetActive(false);
		events.Clear();
		world.Step();
		CHECK(events.Count(false, ContactPhase::Exit, "Ground", "Box3") == 1);
		CHECK(events.Count(false, ContactPhase::Exit, "Ground", "Box4") == 1);
		CHECK(CountExits(events) == 2);
		boxes[4].SetActive(true);
		world.Step(2);
		CHECK(events.Count(false, ContactPhase::Enter, "Ground", "Box4") == 1);
	}

	TEST_CASE("Physics runtime: destroying entities while simulating")
	{
		PhysicsTestWorld world;
		Entity ground = world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f));
		std::vector<Entity> boxes;
		for (int i = 0; i < 20; i++)
			boxes.push_back(world.CreateDynamicBox(fmt::format("Box{}", i), glm::vec3(static_cast<float>(i % 5) * 1.1f, 0.5f + static_cast<float>(i / 5) * 1.05f, 0.0f), glm::vec3(1.0f)));
		Entity parent = world.CreateDynamicBox("Parent", glm::vec3(10.0f, 2.0f, 0.0f), glm::vec3(1.0f));
		Entity child = world.GetScene().CreateEntity("Child", parent);
		child.GetTransform().Translation = glm::vec3(1.0f, 0.0f, 0.0f);
		child.AddComponent<SphereColliderComponent>();
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		const uint32_t initial = physics.GetBodyCount();
		CHECK(initial == 22);

		for (int i = 0; i < 20; i += 2)
		{
			world.Step(3);
			world.GetScene().DestroyEntity(boxes[static_cast<size_t>(i)]);
		}
		// A child collider destroyed: queries ignore it at once, the body is rebuilt at the next step.
		world.GetScene().DestroyEntity(child);
		world.Step();
		RaycastHit hit;
		REQUIRE(physics.Raycast(glm::vec3(11.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, hit));
		CHECK(hit.HitEntity == ground);
		world.Step(60);
		CHECK(physics.GetBodyCount() == 12);
		CHECK(physics.GetBodyInfo(parent)->ColliderCount == 1);

		// Destroying the whole hierarchy at once.
		world.GetScene().DestroyEntity(parent);
		world.Step(5);
		CHECK(physics.GetBodyCount() == 11);
	}

	TEST_CASE("Physics runtime: kinematic, trigger and layer changes")
	{
		PhysicsSceneSpecification specification;
		specification.Matrix.SetCollides(0, 2, false);
		PhysicsTestWorld world(specification);
		Entity floor = world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 100);
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(1.0f), 200);
		Entity crate = world.CreateDynamicBox("Crate", glm::vec3(5.0f, 0.5f, 0.0f), glm::vec3(1.0f), 300);
		Entity ghost = world.CreateDynamicBox("Ghost", glm::vec3(-5.0f, 2.0f, 0.0f), glm::vec3(1.0f), 400);
		ghost.GetComponent<EntityInfoComponent>().Layer = 2;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();

		// The matrix applies from the start: layer 2 passes through the floor (layer 0).
		world.Step(60);
		CHECK(world.GetBodyPosition(ghost).y < -1.0f);

		// Kinematic: stops falling; dynamic again: falls.
		box.GetComponent<RigidbodyComponent>().IsKinematic = true;
		world.Step();
		CHECK(physics.GetBodyInfo(box)->Type == PhysicsBodyType::Kinematic);
		const float frozenY = world.GetBodyPosition(box).y;
		world.Step(20);
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(frozenY));
		box.GetComponent<RigidbodyComponent>().IsKinematic = false;
		world.Step(120);
		CHECK(physics.GetBodyInfo(box)->Type == PhysicsBodyType::Dynamic);
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(0.5f).epsilon(0.02));

		// Changing the crate's layer lets it fall through the floor at the next step.
		REQUIRE(world.StepUntilSleeping(crate));
		crate.GetComponent<EntityInfoComponent>().Layer = 2;
		world.Step(30);
		CHECK(physics.GetBodyInfo(crate)->Layer == 2);
		CHECK(world.GetBodyPosition(crate).y < 0.0f);

		// Ignoring a layer pair at runtime wakes the sleeping bodies on those layers.
		REQUIRE(world.StepUntilSleeping(box));
		physics.SetLayerCollision(0, 0, false);
		CHECK_FALSE(physics.GetLayerCollision(0, 0));
		world.Step(30);
		CHECK(world.GetBodyPosition(box).y < 0.0f);
		physics.SetLayerCollision(0, 0, true);

		// A static floor turned into a trigger stops holding bodies.
		Entity rested = world.CreateDynamicBox("Rested", glm::vec3(8.0f, 0.5f, 0.0f), glm::vec3(1.0f), 500);
		world.Step(30);
		floor.GetComponent<BoxColliderComponent>().IsTrigger = true;
		world.Step(30);
		CHECK(physics.GetBodyInfo(floor)->HasTriggerBody);
		CHECK_FALSE(physics.GetBodyInfo(floor)->HasSolidBody);
		CHECK(world.GetBodyPosition(rested).y < 0.0f);
		CHECK(world.GetEvents().Count(false, ContactPhase::Exit, "Floor", "Rested") == 1);
		CHECK(world.GetEvents().Count(true, ContactPhase::Enter, "Floor", "Rested") == 1);
	}

	TEST_CASE("Physics runtime: project settings and the scene's fixed time step")
	{
		PhysicsSettings settings;
		settings.Gravity = glm::vec3(0.0f, -2.0f, 0.0f);
		settings.SetLayersCollide(1, 3, false);
		const PhysicsSceneSpecification specification = PhysicsSceneSpecification::FromSettings(settings);
		CHECK(specification.Gravity == glm::vec3(0.0f, -2.0f, 0.0f));
		CHECK_FALSE(specification.Matrix.Collides(3, 1));
		CHECK(specification.Matrix.Collides(1, 2));

		PhysicsTestWorld world(specification);
		world.Start();
		CHECK(world.GetPhysics().GetGravity() == glm::vec3(0.0f, -2.0f, 0.0f));
		world.GetPhysics().SetGravity(glm::vec3(0.0f, -20.0f, 0.0f));
		CHECK(world.GetPhysics().GetGravity() == glm::vec3(0.0f, -20.0f, 0.0f));
	}

	TEST_CASE("Physics runtime: stopping and restarting leaves no state behind")
	{
		const Ref<Scene> original = CreateRef<Scene>("Original");
		Entity ground = original->CreateEntityWithUUID(UUID(1), "Ground");
		ground.GetTransform().Translation = glm::vec3(0.0f, -0.5f, 0.0f);
		ground.AddComponent<BoxColliderComponent>().Size = glm::vec3(20.0f, 1.0f, 20.0f);
		Entity box = original->CreateEntityWithUUID(UUID(2), "Box");
		box.GetTransform().Translation = glm::vec3(0.0f, 5.0f, 0.0f);
		box.AddComponent<BoxColliderComponent>();
		box.AddComponent<RigidbodyComponent>().Interpolate = false;

		auto play = [&original]() {
			// Play mode runs on a copy of the edited scene.
			const Ref<Scene> copy = Scene::Copy(*original);
			copy->OnRuntimeStart();
			PhysicsScene* physics = PhysicsScene::Get(*copy);
			REQUIRE(physics != nullptr);
			CHECK(physics->GetBodyCount() == 2);
			for (int i = 0; i < 45; i++)
				copy->OnUpdateRuntime(FixedStep);
			const glm::vec3 position = copy->GetEntityByUUID(UUID(2)).GetTransform().Translation;
			copy->OnRuntimeStop();
			CHECK(PhysicsScene::Get(*copy) == nullptr);
			return position;
		};

		const glm::vec3 first = play();
		const glm::vec3 second = play();
		CHECK(first.y < 4.0f);
		CHECK(first == second);
		CHECK(box.GetTransform().Translation == glm::vec3(0.0f, 5.0f, 0.0f));

		// The same scene started twice.
		original->OnRuntimeStart();
		original->OnUpdateRuntime(FixedStep);
		original->OnRuntimeStop();
		original->OnSimulationStart();
		PhysicsScene* simulation = PhysicsScene::Get(*original);
		REQUIRE(simulation != nullptr);
		CHECK(simulation->GetBodyCount() == 2);
		original->OnSimulationStop();
	}

	TEST_CASE("Physics runtime: simulations are deterministic across runs and worker counts")
	{
		std::string single, multi, repeated;
		{
			ScopedPhysicsWorkers workers(0);
			single = RunDeterminismScene();
		}
		{
			ScopedPhysicsWorkers workers(4);
			multi = RunDeterminismScene();
			repeated = RunDeterminismScene();
		}
		CHECK(single.size() > 1000);
		CHECK(single == multi);
		CHECK(multi == repeated);
	}

	TEST_CASE("Physics runtime: a scene without physics components runs and physics can be absent")
	{
		PhysicsTestWorld world;
		world.CreateEntity("Empty", glm::vec3(0.0f));
		world.Start();
		world.Step(5);
		CHECK(world.GetPhysics().GetBodyCount() == 0);
		world.Stop();

		// Without the global system, scenes run without physics.
		PhysicsSystem::Shutdown();
		{
			Scene scene;
			scene.OnRuntimeStart();
			CHECK(PhysicsScene::Get(scene) == nullptr);
			scene.OnUpdateRuntime(FixedStep);
			scene.OnRuntimeStop();
		}
		REQUIRE(PhysicsSystem::Init());
	}
}
