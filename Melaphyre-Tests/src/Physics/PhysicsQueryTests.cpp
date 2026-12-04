#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float epsilon = 1e-3f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(epsilon)));
	}

	constexpr glm::vec3 Down(0.0f, -1.0f, 0.0f);

}

TEST_SUITE("Physics")
{
	TEST_CASE("Physics queries: raycasts report point, normal and distance for every collider type")
	{
		ScopedFakeMeshProvider meshes;
		PhysicsTestWorld world;
		Entity box = world.CreateStaticBox("Box", glm::vec3(0.0f), glm::vec3(2.0f));
		Entity sphere = world.CreateEntity("Sphere", glm::vec3(10.0f, 0.0f, 0.0f));
		sphere.AddComponent<SphereColliderComponent>().Radius = 1.0f;
		Entity capsule = world.CreateEntity("Capsule", glm::vec3(20.0f, 0.0f, 0.0f));
		capsule.AddComponent<CapsuleColliderComponent>();
		Entity mesh = world.CreateEntity("Mesh", glm::vec3(30.0f, 0.0f, 0.0f));
		mesh.AddComponent<MeshColliderComponent>().Mesh = ScopedFakeMeshProvider::FloorMesh;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();

		RaycastHit hit;
		REQUIRE(physics.Raycast(glm::vec3(0.0f, 10.0f, 0.0f), Down, 100.0f, hit));
		CHECK(hit.HitEntity == box);
		CHECK(hit.BodyEntity == box);
		CHECK(Near(hit.Point, glm::vec3(0.0f, 1.0f, 0.0f)));
		CHECK(Near(hit.Normal, glm::vec3(0.0f, 1.0f, 0.0f)));
		CHECK(hit.Distance == doctest::Approx(9.0f).epsilon(1e-4));

		// Directions need not be normalized.
		REQUIRE(physics.Raycast(glm::vec3(10.0f, 0.0f, -5.0f), glm::vec3(0.0f, 0.0f, 3.0f), 100.0f, hit));
		CHECK(hit.HitEntity == sphere);
		CHECK(Near(hit.Point, glm::vec3(10.0f, 0.0f, -1.0f)));
		CHECK(Near(hit.Normal, glm::vec3(0.0f, 0.0f, -1.0f)));
		CHECK(hit.Distance == doctest::Approx(4.0f).epsilon(1e-4));

		REQUIRE(physics.Raycast(glm::vec3(20.0f, 5.0f, 0.0f), Down, 100.0f, hit));
		CHECK(hit.HitEntity == capsule);
		CHECK(hit.Point.y == doctest::Approx(1.0f).epsilon(1e-3));

		REQUIRE(physics.Raycast(glm::vec3(31.0f, 5.0f, 2.0f), Down, std::numeric_limits<float>::infinity(), hit));
		CHECK(hit.HitEntity == mesh);
		CHECK(Near(hit.Normal, glm::vec3(0.0f, 1.0f, 0.0f)));
		// Back faces of meshes are ignored: a ray from below passes through the floor.
		CHECK_FALSE(physics.Raycast(glm::vec3(31.0f, -5.0f, 2.0f), glm::vec3(0.0f, 1.0f, 0.0f), 100.0f, hit));

		// Too short, or starting inside the box: no hit.
		CHECK_FALSE(physics.Raycast(glm::vec3(0.0f, 10.0f, 0.0f), Down, 5.0f, hit));
		CHECK_FALSE(physics.Raycast(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 0.9f, hit));
		REQUIRE(physics.Raycast(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 100.0f, hit));
		CHECK(hit.HitEntity == sphere);
	}

	TEST_CASE("Physics queries: layer masks and trigger handling")
	{
		PhysicsTestWorld world;
		Entity ground = world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(10.0f, 1.0f, 10.0f), 100);
		Entity layered = world.CreateStaticBox("Layered", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(1.0f), 200);
		layered.GetComponent<EntityInfoComponent>().Layer = 3;
		Entity zone = world.CreateStaticBox("Zone", glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(1.0f), 300);
		zone.GetComponent<BoxColliderComponent>().IsTrigger = true;
		Entity sensor = world.CreateDynamicBox("Sensor", glm::vec3(0.0f, 7.0f, 0.0f), glm::vec3(1.0f), 400);
		sensor.GetComponent<BoxColliderComponent>().IsTrigger = true;
		sensor.GetComponent<RigidbodyComponent>().IsKinematic = true;
		Entity mixed = world.CreateDynamicBox("Mixed", glm::vec3(5.0f, 2.0f, 0.0f), glm::vec3(1.0f), 500);
		mixed.GetComponent<RigidbodyComponent>().IsKinematic = true;
		Entity mixedTrigger = world.GetScene().CreateEntityWithUUID(UUID(600), "MixedTrigger", mixed);
		mixedTrigger.GetTransform().Translation = glm::vec3(0.0f, 3.0f, 0.0f);
		mixedTrigger.AddComponent<BoxColliderComponent>().IsTrigger = true;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();

		const glm::vec3 above(0.0f, 20.0f, 0.0f);
		RaycastHit hit;
		REQUIRE(physics.Raycast(above, Down, 100.0f, hit));
		CHECK(hit.HitEntity == sensor);
		REQUIRE(physics.Raycast(above, Down, 100.0f, hit, AllPhysicsLayers, QueryTriggerInteraction::Ignore));
		CHECK(hit.HitEntity == layered);
		REQUIRE(physics.Raycast(above, Down, 100.0f, hit, ~(1u << 3), QueryTriggerInteraction::Ignore));
		CHECK(hit.HitEntity == ground);
		CHECK_FALSE(physics.Raycast(above, Down, 100.0f, hit, 1u << 5));

		std::vector<RaycastHit> hits;
		CHECK(physics.RaycastAll(above, Down, 100.0f, hits) == 4);
		REQUIRE(hits.size() == 4);
		CHECK(hits[0].HitEntity == sensor);
		CHECK(hits[1].HitEntity == zone);
		CHECK(hits[2].HitEntity == layered);
		CHECK(hits[3].HitEntity == ground);
		CHECK(hits[0].Distance < hits[1].Distance);

		// The global setting, overridden per query.
		physics.SetQueriesHitTriggers(false);
		CHECK(physics.RaycastAll(above, Down, 100.0f, hits) == 2);
		CHECK(physics.RaycastAll(above, Down, 100.0f, hits, AllPhysicsLayers, QueryTriggerInteraction::Collide) == 4);
		physics.SetQueriesHitTriggers(true);

		// A trigger child of a rigidbody with solid colliders.
		const glm::vec3 aboveMixed(5.0f, 20.0f, 0.0f);
		REQUIRE(physics.Raycast(aboveMixed, Down, 100.0f, hit));
		CHECK(hit.HitEntity == mixedTrigger);
		CHECK(hit.BodyEntity == mixed);
		REQUIRE(physics.Raycast(aboveMixed, Down, 100.0f, hit, AllPhysicsLayers, QueryTriggerInteraction::Ignore));
		CHECK(hit.HitEntity == mixed);
	}

	TEST_CASE("Physics queries: RaycastAll reports each body once")
	{
		PhysicsTestWorld world;
		Entity compound = world.CreateDynamicBox("Compound", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(1.0f));
		compound.GetComponent<RigidbodyComponent>().IsKinematic = true;
		Entity child = world.GetScene().CreateEntity("Child", compound);
		child.GetTransform().Translation = glm::vec3(0.0f, -1.5f, 0.0f);
		child.AddComponent<BoxColliderComponent>();
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -2.0f, 0.0f), glm::vec3(4.0f, 1.0f, 4.0f));
		world.Start();

		std::vector<RaycastHit> hits;
		REQUIRE(world.GetPhysics().RaycastAll(glm::vec3(0.0f, 10.0f, 0.0f), Down, 100.0f, hits) == 2);
		CHECK(hits[0].BodyEntity == compound);
		CHECK(hits[0].HitEntity == compound);
		CHECK(hits[0].Point.y == doctest::Approx(2.5f));
		CHECK(hits[1].Point.y == doctest::Approx(-1.5f));
	}

	TEST_CASE("Physics queries: sphere casts and overlaps")
	{
		PhysicsTestWorld world;
		Entity a = world.CreateStaticBox("A", glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f), 300);
		Entity b = world.CreateStaticBox("B", glm::vec3(3.0f, 0.0f, 0.0f), glm::vec3(1.0f), 100);
		b.AddComponent<SphereColliderComponent>().Radius = 0.8f;
		Entity c = world.CreateStaticBox("C", glm::vec3(10.0f, 0.0f, 0.0f), glm::vec3(1.0f), 200);
		c.GetComponent<EntityInfoComponent>().Layer = 4;
		world.Start();
		PhysicsScene& physics = world.GetPhysics();

		RaycastHit hit;
		REQUIRE(physics.SphereCast(glm::vec3(-5.0f, 0.0f, 0.0f), 0.5f, glm::vec3(1.0f, 0.0f, 0.0f), 100.0f, hit));
		CHECK(hit.HitEntity == a);
		CHECK(hit.Distance == doctest::Approx(4.0f).epsilon(1e-3));
		CHECK(Near(hit.Point, glm::vec3(-0.5f, 0.0f, 0.0f)));
		CHECK(Near(hit.Normal, glm::vec3(-1.0f, 0.0f, 0.0f)));
		// Colliders the sphere overlaps at the start are ignored.
		REQUIRE(physics.SphereCast(glm::vec3(0.0f, 0.0f, 0.0f), 0.5f, glm::vec3(1.0f, 0.0f, 0.0f), 100.0f, hit));
		CHECK(hit.HitEntity == b);

		std::vector<Entity> found;
		CHECK(physics.OverlapSphere(glm::vec3(1.5f, 0.0f, 0.0f), 1.5f, found) == 2);
		REQUIRE(found.size() == 2);
		// Sorted by UUID; B (two colliders) appears once.
		CHECK(found[0] == b);
		CHECK(found[1] == a);
		CHECK(physics.OverlapSphere(glm::vec3(1.5f, 20.0f, 0.0f), 1.0f, found) == 0);

		const glm::quat yaw = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		CHECK(physics.OverlapBox(glm::vec3(5.0f, 0.0f, 0.0f), glm::vec3(10.0f, 1.0f, 1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), found) == 3);
		CHECK(physics.OverlapBox(glm::vec3(5.0f, 0.0f, 0.0f), glm::vec3(10.0f, 1.0f, 1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), found, ~(1u << 4)) == 2);
		CHECK(physics.OverlapBox(glm::vec3(10.0f, 0.0f, 0.0f), glm::vec3(0.2f), yaw, found) == 1);
		CHECK(found.front() == c);
	}

	TEST_CASE("Physics queries: invalid input returns nothing and warns")
	{
		PhysicsLogCapture log;
		PhysicsTestWorld world;
		world.CreateStaticBox("Box", glm::vec3(0.0f), glm::vec3(1.0f));
		world.Start();
		PhysicsScene& physics = world.GetPhysics();
		const float nan = std::numeric_limits<float>::quiet_NaN();

		RaycastHit hit;
		std::vector<RaycastHit> hits;
		std::vector<Entity> found;
		CHECK_FALSE(physics.Raycast(glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.0f), 10.0f, hit));
		CHECK_FALSE(physics.Raycast(glm::vec3(nan), Down, 10.0f, hit));
		CHECK_FALSE(physics.Raycast(glm::vec3(0.0f, 5.0f, 0.0f), Down, -1.0f, hit));
		CHECK(physics.RaycastAll(glm::vec3(0.0f, 5.0f, 0.0f), Down, nan, hits) == 0);
		CHECK_FALSE(physics.SphereCast(glm::vec3(0.0f, 5.0f, 0.0f), -1.0f, Down, 10.0f, hit));
		CHECK(physics.OverlapSphere(glm::vec3(0.0f), 0.0f, found) == 0);
		CHECK(physics.OverlapBox(glm::vec3(0.0f), glm::vec3(-1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), found) == 0);
		CHECK(log.Contains(LogLevel::Warning, "Physics.Raycast: the direction is zero"));
		CHECK(log.Contains(LogLevel::Warning, "Physics.SphereCast"));
		CHECK(log.Contains(LogLevel::Warning, "Physics.OverlapSphere"));
		CHECK(log.Contains(LogLevel::Warning, "Physics.OverlapBox"));
		// Rate-limited: repeating a bad call does not flood the log.
		for (int i = 0; i < 10; i++)
			physics.Raycast(glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.0f), 10.0f, hit);
		CHECK(log.Count(LogLevel::Warning, "Physics.Raycast:") == 1);

		// Infinite distance works.
		CHECK(physics.Raycast(glm::vec3(0.0f, 5.0f, 0.0f), Down, std::numeric_limits<float>::infinity(), hit));
	}

	TEST_CASE("Physics queries: colliders added this frame appear at the next step")
	{
		PhysicsTestWorld world;
		world.Start();
		Entity box = world.CreateStaticBox("Late", glm::vec3(0.0f), glm::vec3(1.0f));
		RaycastHit hit;
		CHECK_FALSE(world.GetPhysics().Raycast(glm::vec3(0.0f, 5.0f, 0.0f), Down, 10.0f, hit));
		world.Step();
		REQUIRE(world.GetPhysics().Raycast(glm::vec3(0.0f, 5.0f, 0.0f), Down, 10.0f, hit));
		CHECK(hit.HitEntity == box);
	}
}
