#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

TEST_SUITE("Physics")
{
	TEST_CASE("Physics: static entities get static bodies for each collider type")
	{
		ScopedFakeMeshProvider meshes;
		PhysicsTestWorld world;
		Entity box = world.CreateStaticBox("Box", glm::vec3(0.0f), glm::vec3(1.0f));
		Entity sphere = world.CreateEntity("Sphere", glm::vec3(5.0f, 0.0f, 0.0f));
		sphere.AddComponent<SphereColliderComponent>();
		Entity capsule = world.CreateEntity("Capsule", glm::vec3(10.0f, 0.0f, 0.0f));
		capsule.AddComponent<CapsuleColliderComponent>();
		Entity mesh = world.CreateEntity("Mesh", glm::vec3(15.0f, 0.0f, 0.0f));
		mesh.AddComponent<MeshColliderComponent>().Mesh = ScopedFakeMeshProvider::CubeMesh;
		Entity trigger = world.CreateEntity("Trigger", glm::vec3(20.0f, 0.0f, 0.0f));
		trigger.AddComponent<BoxColliderComponent>().IsTrigger = true;
		Entity both = world.CreateStaticBox("Both", glm::vec3(25.0f, 0.0f, 0.0f), glm::vec3(1.0f));
		both.AddComponent<SphereColliderComponent>().IsTrigger = true;
		world.Start();

		for (Entity entity : { box, sphere, capsule, mesh })
		{
			const std::optional<PhysicsBodyInfo> info = world.GetPhysics().GetBodyInfo(entity);
			REQUIRE(info.has_value());
			CHECK(info->Type == PhysicsBodyType::Static);
			CHECK(info->HasSolidBody);
			CHECK_FALSE(info->HasTriggerBody);
			CHECK_FALSE(info->IsActive);
			CHECK(info->ColliderCount == 1);
		}
		CHECK(world.GetBodyPosition(mesh) == glm::vec3(15.0f, 0.0f, 0.0f));

		const std::optional<PhysicsBodyInfo> triggerInfo = world.GetPhysics().GetBodyInfo(trigger);
		REQUIRE(triggerInfo.has_value());
		CHECK_FALSE(triggerInfo->HasSolidBody);
		CHECK(triggerInfo->HasTriggerBody);
		// Static triggers are always-active kinematic sensors.
		CHECK(triggerInfo->IsActive);

		const std::optional<PhysicsBodyInfo> bothInfo = world.GetPhysics().GetBodyInfo(both);
		REQUIRE(bothInfo.has_value());
		CHECK(bothInfo->HasSolidBody);
		CHECK(bothInfo->HasTriggerBody);
		CHECK(bothInfo->ColliderCount == 2);
		CHECK(world.GetPhysics().GetBodyCount() == 7);
	}

	TEST_CASE("Physics: a rigidbody owns the colliders of its subtree down to the next rigidbody")
	{
		PhysicsTestWorld world;
		Entity parent = world.CreateDynamicBox("Parent", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		Entity child = world.GetScene().CreateEntity("Child", parent);
		child.GetTransform().Translation = glm::vec3(2.0f, 0.0f, 0.0f);
		child.AddComponent<SphereColliderComponent>();
		Entity grandchild = world.GetScene().CreateEntity("Grandchild", child);
		grandchild.AddComponent<CapsuleColliderComponent>();
		Entity ownBody = world.GetScene().CreateEntity("OwnBody", parent);
		ownBody.AddComponent<BoxColliderComponent>();
		ownBody.AddComponent<RigidbodyComponent>();
		world.Start();

		std::optional<PhysicsBodyInfo> info = world.GetPhysics().GetBodyInfo(parent);
		REQUIRE(info.has_value());
		CHECK(info->Type == PhysicsBodyType::Dynamic);
		CHECK(info->ColliderCount == 3);
		CHECK_FALSE(world.GetPhysics().GetBodyInfo(child).has_value());
		REQUIRE(world.GetPhysics().GetBodyInfo(ownBody).has_value());
		CHECK(world.GetPhysics().GetBodyInfo(ownBody)->ColliderCount == 1);

		// Deactivating a child removes its colliders at the next step.
		child.GetComponent<EntityInfoComponent>().Active = false;
		world.Step();
		info = world.GetPhysics().GetBodyInfo(parent);
		REQUIRE(info.has_value());
		CHECK(info->ColliderCount == 1);
		child.GetComponent<EntityInfoComponent>().Active = true;
		world.Step();
		CHECK(world.GetPhysics().GetBodyInfo(parent)->ColliderCount == 3);
	}

	TEST_CASE("Physics: mass override and the center of mass of trigger children")
	{
		PhysicsTestWorld world;
		Entity heavy = world.CreateDynamicBox("Heavy", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		heavy.GetComponent<RigidbodyComponent>().Mass = 10.0f;
		heavy.GetComponent<RigidbodyComponent>().UseGravity = false;

		auto makeBody = [&](const std::string& name, float x, bool childIsTrigger) {
			Entity body = world.CreateDynamicBox(name, glm::vec3(x, 10.0f, 0.0f), glm::vec3(1.0f));
			body.GetComponent<RigidbodyComponent>().UseGravity = false;
			Entity child = world.GetScene().CreateEntity(name + "Child", body);
			child.GetTransform().Translation = glm::vec3(2.0f, 0.0f, 0.0f);
			child.AddComponent<SphereColliderComponent>().IsTrigger = childIsTrigger;
			return body;
		};
		Entity mixed = makeBody("Mixed", 10.0f, true);
		Entity solid = makeBody("Solid", 20.0f, false);
		world.Start();

		const std::optional<PhysicsBodyInfo> heavyInfo = world.GetPhysics().GetBodyInfo(heavy);
		REQUIRE(heavyInfo.has_value());
		CHECK(heavyInfo->Mass == doctest::Approx(10.0f).epsilon(1e-4));

		const std::optional<PhysicsBodyInfo> mixedInfo = world.GetPhysics().GetBodyInfo(mixed);
		REQUIRE(mixedInfo.has_value());
		CHECK_FALSE(mixedInfo->IsSensor);
		CHECK(mixedInfo->ColliderCount == 2);
		// The trigger does not move the center of mass away from the solid box.
		CHECK(glm::distance(mixedInfo->CenterOfMass, glm::vec3(10.0f, 10.0f, 0.0f)) < 1e-4f);
		CHECK(mixedInfo->Mass == doctest::Approx(1.0f).epsilon(1e-4));
		const std::optional<PhysicsBodyInfo> solidInfo = world.GetPhysics().GetBodyInfo(solid);
		REQUIRE(solidInfo.has_value());
		CHECK(solidInfo->CenterOfMass.x > 20.1f);
		CHECK(world.GetBodyPosition(solid) == glm::vec3(20.0f, 10.0f, 0.0f));
	}

	TEST_CASE("Physics: frozen axes, all axes frozen, gravity and damping")
	{
		PhysicsLogCapture log;
		PhysicsTestWorld world;
		Entity frozen = world.CreateDynamicBox("Frozen", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		frozen.GetComponent<RigidbodyComponent>().FreezePosition = glm::bvec3(false, true, false);
		Entity locked = world.CreateDynamicBox("Locked", glm::vec3(5.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		locked.GetComponent<RigidbodyComponent>().FreezePosition = glm::bvec3(true);
		locked.GetComponent<RigidbodyComponent>().FreezeRotation = glm::bvec3(true);
		Entity floating = world.CreateDynamicBox("Floating", glm::vec3(10.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		floating.GetComponent<RigidbodyComponent>().UseGravity = false;
		Entity damped = world.CreateDynamicBox("Damped", glm::vec3(15.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		damped.GetComponent<RigidbodyComponent>().UseGravity = false;
		damped.GetComponent<RigidbodyComponent>().LinearDamping = 5.0f;
		Entity free = world.CreateDynamicBox("Free", glm::vec3(20.0f, 10.0f, 0.0f), glm::vec3(1.0f));
		free.GetComponent<RigidbodyComponent>().UseGravity = false;
		free.GetComponent<RigidbodyComponent>().LinearDamping = 0.0f;
		world.Start();

		PhysicsScene& physics = world.GetPhysics();
		CHECK(physics.GetBodyInfo(locked)->Type == PhysicsBodyType::Kinematic);
		CHECK(log.Contains(LogLevel::Warning, "every position and rotation axis is frozen"));

		physics.SetLinearVelocity(frozen, glm::vec3(1.0f, 0.0f, 0.0f));
		physics.SetLinearVelocity(damped, glm::vec3(10.0f, 0.0f, 0.0f));
		physics.SetLinearVelocity(free, glm::vec3(10.0f, 0.0f, 0.0f));
		world.Step(30);
		CHECK(world.GetBodyPosition(frozen).y == doctest::Approx(10.0f));
		CHECK(world.GetBodyPosition(frozen).x > 0.4f);
		CHECK(world.GetBodyPosition(floating).y == doctest::Approx(10.0f));
		CHECK(world.GetBodyPosition(locked) == glm::vec3(5.0f, 10.0f, 0.0f));
		CHECK(physics.GetLinearVelocity(damped).x < 1.0f);
		CHECK(physics.GetLinearVelocity(free).x == doctest::Approx(10.0f));

		// Freezing an axis at runtime masks the velocity along it.
		physics.SetLinearVelocity(floating, glm::vec3(0.0f, 0.0f, 5.0f));
		world.Step();
		floating.GetComponent<RigidbodyComponent>().FreezePosition = glm::bvec3(false, false, true);
		world.Step();
		CHECK(physics.GetLinearVelocity(floating).z == 0.0f);
		const float z = world.GetBodyPosition(floating).z;
		world.Step(10);
		CHECK(world.GetBodyPosition(floating).z == doctest::Approx(z));
	}

	TEST_CASE("Physics: continuous collision stops a fast body at a thin wall")
	{
		auto run = [](bool continuous) {
			PhysicsTestWorld world;
			world.CreateStaticBox("Wall", glm::vec3(5.0f, 0.0f, 0.0f), glm::vec3(0.01f, 4.0f, 4.0f));
			Entity bullet = world.CreateDynamicSphere("Bullet", glm::vec3(0.3f, 0.0f, 0.0f), 0.1f);
			RigidbodyComponent& rigidbody = bullet.GetComponent<RigidbodyComponent>();
			rigidbody.UseGravity = false;
			rigidbody.LinearDamping = 0.0f;
			rigidbody.ContinuousCollision = continuous;
			world.Start();
			world.GetPhysics().SetLinearVelocity(bullet, glm::vec3(300.0f, 0.0f, 0.0f));
			world.Step(4);
			return world.GetBodyPosition(bullet).x;
		};

		CHECK(run(false) > 5.5f);
		CHECK(run(true) < 5.0f);
	}

	TEST_CASE("Physics: zero scale skips spheres but keeps flat boxes")
	{
		PhysicsLogCapture log;
		PhysicsTestWorld world;
		Entity sphere = world.CreateEntity("FlatSphere", glm::vec3(0.0f, 0.0f, 10.0f));
		sphere.GetTransform().Scale = glm::vec3(1.0f, 0.0f, 1.0f);
		sphere.AddComponent<SphereColliderComponent>();
		Entity floor = world.CreateStaticBox("Floor", glm::vec3(0.0f), glm::vec3(10.0f, 1.0f, 10.0f));
		floor.GetTransform().Scale = glm::vec3(1.0f, 0.0f, 1.0f);
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f));
		world.Start();

		CHECK_FALSE(world.GetPhysics().GetBodyInfo(sphere).has_value());
		CHECK(log.Contains(LogLevel::Warning, "zero component"));
		REQUIRE(world.GetPhysics().GetBodyInfo(floor).has_value());
		world.StepUntilSleeping(box);
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(0.5f).epsilon(0.02));
	}

	TEST_CASE("Physics: compound shapes with center offsets")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		Entity offset = world.CreateDynamicBox("Offset", glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(1.0f));
		offset.GetComponent<BoxColliderComponent>().Center = glm::vec3(0.0f, 0.5f, 0.0f);
		// A wide flat box below the origin and a sphere above it.
		Entity compound = world.CreateDynamicBox("Compound", glm::vec3(5.0f, 3.0f, 0.0f), glm::vec3(2.0f, 0.2f, 2.0f));
		compound.GetComponent<BoxColliderComponent>().Center = glm::vec3(0.0f, -1.0f, 0.0f);
		SphereColliderComponent& head = compound.AddComponent<SphereColliderComponent>();
		head.Radius = 0.5f;
		head.Center = glm::vec3(0.0f, 1.0f, 0.0f);
		world.Start();

		CHECK(world.GetPhysics().GetBodyInfo(compound)->ColliderCount == 2);
		world.StepUntilSleeping(offset);
		world.StepUntilSleeping(compound);
		// The box sits above its origin, so the entity rests at the floor.
		CHECK(world.GetBodyPosition(offset).y == doctest::Approx(0.0f).epsilon(0.02));
		// The flat box's bottom is 1.1 below the origin.
		CHECK(world.GetBodyPosition(compound).y == doctest::Approx(1.1f).epsilon(0.02));
	}

	TEST_CASE("Physics: scale and size changes rebuild shapes and keep the mass")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(1.0f));
		box.GetComponent<RigidbodyComponent>().Mass = 3.0f;
		box.GetComponent<RigidbodyComponent>().Interpolate = false;
		world.Start();
		REQUIRE(world.StepUntilSleeping(box));
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(0.5f).epsilon(0.02));

		box.GetTransform().Scale = glm::vec3(2.0f);
		world.Step();
		CHECK(world.GetPhysics().GetBodyInfo(box)->Mass == doctest::Approx(3.0f).epsilon(1e-4));
		world.Step(120);
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(1.0f).epsilon(0.02));

		box.GetComponent<BoxColliderComponent>().Size = glm::vec3(2.0f);
		world.Step(120);
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(2.0f).epsilon(0.02));
		CHECK(world.GetPhysics().GetBodyInfo(box)->Mass == doctest::Approx(3.0f).epsilon(1e-4));
	}

	TEST_CASE("Physics: mesh colliders through the mesh provider")
	{
		ScopedFakeMeshProvider meshes;
		PhysicsLogCapture log;
		PhysicsTestWorld world;
		Entity floor = world.CreateEntity("MeshFloor", glm::vec3(0.0f));
		floor.AddComponent<MeshColliderComponent>().Mesh = ScopedFakeMeshProvider::FloorMesh;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(1.0f));

		// A non-convex mesh on a dynamic body falls back to its hull.
		Entity hull = world.CreateEntity("Hull", glm::vec3(3.0f, 2.0f, 0.0f));
		hull.AddComponent<MeshColliderComponent>().Mesh = ScopedFakeMeshProvider::CubeMesh;
		hull.AddComponent<RigidbodyComponent>();
		// The MeshRenderer's mesh is used when the collider has none.
		Entity rendered = world.CreateEntity("Rendered", glm::vec3(-3.0f, 2.0f, 0.0f));
		rendered.AddComponent<MeshRendererComponent>().Mesh = ScopedFakeMeshProvider::CubeMesh;
		rendered.AddComponent<MeshColliderComponent>().Convex = true;
		rendered.AddComponent<RigidbodyComponent>();

		Entity empty = world.CreateEntity("Empty", glm::vec3(0.0f, 0.0f, 30.0f));
		empty.AddComponent<MeshColliderComponent>().Mesh = ScopedFakeMeshProvider::EmptyMesh;
		Entity missing = world.CreateEntity("Missing", glm::vec3(0.0f, 0.0f, 40.0f));
		missing.AddComponent<MeshColliderComponent>().Mesh = ScopedFakeMeshProvider::MissingMesh;
		Entity none = world.CreateEntity("NoMesh", glm::vec3(0.0f, 0.0f, 50.0f));
		none.AddComponent<MeshColliderComponent>();
		// Points on a line have no convex hull: a box around them is used.
		Entity line = world.CreateEntity("Line", glm::vec3(0.0f, 0.0f, 60.0f));
		MeshColliderComponent& lineCollider = line.AddComponent<MeshColliderComponent>();
		lineCollider.Mesh = ScopedFakeMeshProvider::LineMesh;
		lineCollider.Convex = true;
		world.Start();

		CHECK(log.Contains(LogLevel::Warning, "convex hull is used"));
		CHECK(log.Contains(LogLevel::Warning, "has no triangles"));
		CHECK(log.Contains(LogLevel::Warning, "mesh 99 is not loaded"));
		CHECK(log.Contains(LogLevel::Warning, "has no mesh"));
		CHECK(log.Contains(LogLevel::Warning, "degenerate"));
		CHECK_FALSE(world.GetPhysics().GetBodyInfo(empty).has_value());
		CHECK_FALSE(world.GetPhysics().GetBodyInfo(missing).has_value());
		CHECK_FALSE(world.GetPhysics().GetBodyInfo(none).has_value());
		CHECK(world.GetPhysics().GetBodyInfo(line).has_value());

		world.Step(180);
		CHECK(world.GetBodyPosition(box).y == doctest::Approx(0.5f).epsilon(0.02));
		CHECK(world.GetBodyPosition(hull).y == doctest::Approx(0.5f).epsilon(0.02));
		CHECK(world.GetBodyPosition(rendered).y == doctest::Approx(0.5f).epsilon(0.02));
	}

	TEST_CASE("Physics: the body limit leaves extra entities without a body")
	{
		PhysicsLogCapture log;
		PhysicsSceneSpecification specification;
		specification.MaxBodies = 4;
		PhysicsTestWorld world(specification);
		for (int i = 0; i < 5; i++)
			world.CreateStaticBox(fmt::format("Box{}", i), glm::vec3(static_cast<float>(i) * 2.0f, 0.0f, 0.0f), glm::vec3(1.0f), 100 + static_cast<uint64_t>(i));
		world.Start();
		CHECK(world.GetPhysics().GetBodyCount() == 4);
		CHECK(log.Contains(LogLevel::Error, "limit of 4 bodies"));
		CHECK_FALSE(world.GetPhysics().GetBodyInfo(world.GetScene().FindEntityByName("Box4")).has_value());
		world.Step(5);
	}
}
