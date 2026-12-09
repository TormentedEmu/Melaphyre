#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/ColliderWireframes.h"
#include "Melaphyre/Physics/PhysicsSetup.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

#include <string>
#include <string_view>
#include <vector>

// What an editor says about physics components before the scene runs (PhysicsSetup.h), checked against
// what the simulation then does with the same entities.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// The messages about one component of the entity, joined by '|'.
	std::string NotesOf(Entity entity, std::string_view component)
	{
		std::string joined;
		for (const PhysicsSetupNote& note : GetPhysicsSetupNotes(entity))
		{
			if (note.Component != component)
				continue;
			if (!joined.empty())
				joined += '|';
			joined += note.Message;
		}
		return joined;
	}

	bool Contains(const std::string& text, std::string_view part)
	{
		return text.find(part) != std::string::npos;
	}

	Entity AddChild(PhysicsTestWorld& world, Entity parent, const std::string& name)
	{
		Entity child = world.CreateEntity(name, glm::vec3(0.0f));
		REQUIRE(world.GetScene().SetParent(child, parent, false).IsOk());
		return child;
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("Physics setup: a rigidbody without a solid collider is noted, and it does fall through the floor")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f));

		// The reported setup: a Rigidbody on the entity that holds a model, and no collider anywhere.
		Entity bare = world.CreateEntity("Bare", glm::vec3(0.0f, 2.0f, 0.0f));
		bare.AddComponent<RigidbodyComponent>().Interpolate = false;
		AddChild(world, bare, "Model");
		const std::string bareNote = NotesOf(bare, "Rigidbody");
		CHECK(Contains(bareNote, "No collider on this entity or its children"));
		CHECK(Contains(bareNote, "gravity pulls it through the floor"));
		CHECK(Contains(bareNote, "Add a Box, Sphere, Capsule or Mesh Collider"));
		CHECK(GetPhysicsSetupNotes(bare).size() == 1);

		// A collider on a child belongs to the body.
		Entity compound = world.CreateEntity("Compound", glm::vec3(5.0f, 2.0f, 0.0f));
		compound.AddComponent<RigidbodyComponent>().Interpolate = false;
		AddChild(world, AddChild(world, compound, "Model"), "Hull").AddComponent<SphereColliderComponent>();
		CHECK(GetPhysicsSetupNotes(compound).empty());

		// Triggers stop nothing.
		Entity sensor = world.CreateEntity("Sensor", glm::vec3(10.0f, 2.0f, 0.0f));
		sensor.AddComponent<RigidbodyComponent>().Interpolate = false;
		sensor.AddComponent<BoxColliderComponent>().IsTrigger = true;
		const std::string sensorNote = NotesOf(sensor, "Rigidbody");
		CHECK(Contains(sensorNote, "Only trigger colliders"));
		CHECK(Contains(sensorNote, "gravity pulls it through the floor"));

		// Bodies gravity does not move are still told that nothing can touch them, without the fall.
		Entity kinematic = world.CreateEntity("Kinematic", glm::vec3(15.0f, 2.0f, 0.0f));
		kinematic.AddComponent<RigidbodyComponent>().IsKinematic = true;
		Entity weightless = world.CreateEntity("Weightless", glm::vec3(20.0f, 2.0f, 0.0f));
		weightless.AddComponent<RigidbodyComponent>().UseGravity = false;
		Entity held = world.CreateEntity("Held", glm::vec3(25.0f, 2.0f, 0.0f));
		held.AddComponent<RigidbodyComponent>().FreezePosition = glm::bvec3(false, true, false);
		Entity frozen = world.CreateEntity("Frozen", glm::vec3(30.0f, 2.0f, 0.0f));
		RigidbodyComponent& frozenBody = frozen.AddComponent<RigidbodyComponent>();
		frozenBody.FreezePosition = glm::bvec3(true);
		frozenBody.FreezeRotation = glm::bvec3(true);
		for (Entity entity : { kinematic, weightless, held, frozen })
		{
			CAPTURE(entity.GetName());
			const std::string note = NotesOf(entity, "Rigidbody");
			CHECK(Contains(note, "nothing can touch this body."));
			CHECK_FALSE(Contains(note, "gravity"));
		}

		// Colliders that are not the body's: below an inactive child, below another rigidbody, below a
		// character controller.
		Entity hollow = world.CreateEntity("Hollow", glm::vec3(-5.0f, 2.0f, 0.0f));
		hollow.AddComponent<RigidbodyComponent>();
		Entity off = AddChild(world, hollow, "Off");
		off.AddComponent<BoxColliderComponent>();
		off.GetComponent<EntityInfoComponent>().Active = false;
		AddChild(world, off, "Below Off").AddComponent<BoxColliderComponent>();
		Entity inner = AddChild(world, hollow, "Inner");
		inner.AddComponent<RigidbodyComponent>();
		inner.AddComponent<SphereColliderComponent>();
		Entity walker = AddChild(world, hollow, "Walker");
		walker.AddComponent<CharacterControllerComponent>();
		AddChild(world, walker, "Shield").AddComponent<BoxColliderComponent>();
		CHECK(Contains(NotesOf(hollow, "Rigidbody"), "No collider"));
		CHECK(GetPhysicsSetupNotes(inner).empty());
		CHECK(GetPhysicsSetupNotes(walker).empty());
		// Colliders alone, and entities without physics, have nothing to say.
		CHECK(GetPhysicsSetupNotes(off).empty());
		CHECK(GetPhysicsSetupNotes(world.CreateEntity("Plain", glm::vec3(0.0f))).empty());
		CHECK(GetPhysicsSetupNotes(Entity()).empty());

		// What the notes promise: the bare body and the sensor fall through the floor, the compound lands on it.
		world.Start();
		world.Step(120);
		CHECK(world.GetBodyPosition(bare).y < -5.0f);
		CHECK(world.GetBodyPosition(sensor).y < -5.0f);
		CHECK(world.GetBodyPosition(compound).y == doctest::Approx(0.5f).epsilon(0.05));
		CHECK(world.GetBodyPosition(kinematic).y == doctest::Approx(2.0f));
		CHECK(world.GetBodyPosition(weightless).y == doctest::Approx(2.0f));
		CHECK(world.GetBodyPosition(held).y == doctest::Approx(2.0f));
	}

	TEST_CASE("Physics setup: a character controller's Rigidbody and colliders are noted as ignored")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		Entity plain = world.CreateEntity("Plain", glm::vec3(0.0f, 1.0f, 0.0f));
		plain.AddComponent<CharacterControllerComponent>();
		CHECK(GetPhysicsSetupNotes(plain).empty());

		Entity both = world.CreateEntity("Both", glm::vec3(5.0f, 1.0f, 0.0f));
		both.AddComponent<CharacterControllerComponent>();
		both.AddComponent<RigidbodyComponent>();
		const std::string note = NotesOf(both, "CharacterController");
		CHECK(Contains(note, "A Character Controller is its own collider"));
		CHECK(Contains(note, "the Rigidbody and the colliders of this entity are ignored"));
		// The ignored Rigidbody is not also told that it has no collider.
		CHECK(NotesOf(both, "Rigidbody").empty());

		Entity capsule = world.CreateEntity("Capsule", glm::vec3(10.0f, 1.0f, 0.0f));
		capsule.AddComponent<CharacterControllerComponent>();
		capsule.AddComponent<CapsuleColliderComponent>();
		CHECK(Contains(NotesOf(capsule, "CharacterController"), "are ignored"));

		// The simulation says the same when the scene starts, and the ignored Rigidbody does not fall.
		const PhysicsLogCapture log;
		world.Start();
		world.Step(60);
		CHECK(log.Count(LogLevel::Warning, "a Character Controller is its own collider") == 2);
		CHECK(world.GetTransformPosition(both).y == doctest::Approx(1.0f));
	}

	TEST_CASE("Physics setup: a mesh collider that is replaced by its convex hull is noted")
	{
		ScopedFakeMeshProvider meshes;
		PhysicsTestWorld world;
		const auto addMesh = [&](Entity entity, bool convex, bool trigger) {
			MeshColliderComponent& collider = entity.AddComponent<MeshColliderComponent>();
			collider.Mesh = ScopedFakeMeshProvider::CubeMesh;
			collider.Convex = convex;
			collider.IsTrigger = trigger;
		};

		Entity level = world.CreateEntity("Level", glm::vec3(0.0f));
		addMesh(level, false, false);
		CHECK(GetPhysicsSetupNotes(level).empty());

		Entity crate = world.CreateEntity("Crate", glm::vec3(5.0f, 0.0f, 0.0f));
		crate.AddComponent<RigidbodyComponent>();
		addMesh(crate, false, false);
		CHECK(Contains(NotesOf(crate, "MeshCollider"), "must be convex: the mesh's convex hull is used"));
		CHECK(NotesOf(crate, "Rigidbody").empty());

		// The body is the nearest rigidbody above the collider.
		Entity ship = world.CreateEntity("Ship", glm::vec3(10.0f, 0.0f, 0.0f));
		ship.AddComponent<RigidbodyComponent>();
		Entity hull = AddChild(world, AddChild(world, ship, "Model"), "Hull");
		addMesh(hull, false, false);
		CHECK(Contains(NotesOf(hull, "MeshCollider"), "must be convex"));
		ship.GetComponent<RigidbodyComponent>().IsKinematic = true;
		CHECK(GetPhysicsSetupNotes(hull).empty());
		ship.GetComponent<RigidbodyComponent>().IsKinematic = false;
		hull.GetComponent<MeshColliderComponent>().Convex = true;
		CHECK(GetPhysicsSetupNotes(hull).empty());

		// Under a character controller a collider is static.
		Entity walker = world.CreateEntity("Walker", glm::vec3(15.0f, 0.0f, 0.0f));
		walker.AddComponent<RigidbodyComponent>();
		Entity controller = AddChild(world, walker, "Controller");
		controller.AddComponent<CharacterControllerComponent>();
		Entity shield = AddChild(world, controller, "Shield");
		addMesh(shield, false, false);
		CHECK(GetPhysicsSetupNotes(shield).empty());

		Entity zone = world.CreateEntity("Zone", glm::vec3(20.0f, 0.0f, 0.0f));
		addMesh(zone, false, true);
		CHECK(Contains(NotesOf(zone, "MeshCollider"), "A mesh trigger is always convex"));
		zone.GetComponent<MeshColliderComponent>().Convex = true;
		CHECK(GetPhysicsSetupNotes(zone).empty());
		zone.GetComponent<MeshColliderComponent>().Convex = false;

		// The simulation warns about exactly the noted colliders.
		const PhysicsLogCapture log;
		world.Start();
		world.Step(1);
		CHECK(log.Count(LogLevel::Warning, "'Crate': non-convex mesh colliders only work") == 1);
		CHECK(log.Count(LogLevel::Warning, "'Zone': non-convex mesh colliders only work") == 1);
		CHECK(log.Count(LogLevel::Warning, "non-convex mesh colliders only work") == 2);
	}

	TEST_CASE("Physics setup: the outlines of an entity's subtree skip inactive branches")
	{
		PhysicsTestWorld world;
		Entity root = world.CreateStaticBox("Root", glm::vec3(0.0f), glm::vec3(1.0f));
		Entity model = AddChild(world, root, "Model");
		AddChild(world, model, "Zone").AddComponent<SphereColliderComponent>().IsTrigger = true;
		Entity off = AddChild(world, root, "Off");
		off.AddComponent<BoxColliderComponent>();
		off.GetComponent<EntityInfoComponent>().Active = false;
		AddChild(world, off, "Below Off").AddComponent<BoxColliderComponent>();
		Entity walker = AddChild(world, root, "Walker");
		walker.AddComponent<CharacterControllerComponent>();

		ColliderWireframes lines;
		AppendColliderWireframes(root, lines, 16);
		const size_t boxLines = lines.Solid.size();
		CHECK(boxLines == 12);
		lines.Clear();
		AppendColliderWireframes(walker, lines, 16);
		const size_t capsuleLines = lines.Solid.size();
		CHECK(capsuleLines > 0);

		lines.Clear();
		AppendSubtreeColliderWireframes(root, lines, 16);
		CHECK(lines.Solid.size() == boxLines + capsuleLines);
		CHECK(lines.Trigger.size() == 48);
		CHECK(lines.Invalid.empty());

		// From a child: only what is below it.
		lines.Clear();
		AppendSubtreeColliderWireframes(model, lines, 16);
		CHECK(lines.Solid.empty());
		CHECK(lines.Trigger.size() == 48);

		// An inactive entity, one under an inactive parent and an invalid one draw nothing.
		lines.Clear();
		AppendSubtreeColliderWireframes(off, lines, 16);
		AppendSubtreeColliderWireframes(world.GetScene().FindEntityByName("Below Off"), lines, 16);
		AppendSubtreeColliderWireframes(Entity(), lines, 16);
		CHECK(lines.Solid.empty());
		CHECK(lines.Trigger.empty());
		off.GetComponent<EntityInfoComponent>().Active = true;
		AppendSubtreeColliderWireframes(off, lines, 16);
		CHECK(lines.Solid.size() == 2 * boxLines);
	}
}
