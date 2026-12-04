#include <doctest/doctest.h>

#include "Physics/PhysicsTestUtils.h"

#include "Melaphyre/Physics/ColliderWireframes.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	Result<Value> Invoke(Entity entity, std::string_view component, std::string_view method, std::vector<Value> arguments = {})
	{
		const ComponentInfo* info = ComponentRegistry::Find(component);
		REQUIRE(info != nullptr);
		const MethodInfo* found = info->FindMethod(method);
		REQUIRE(found != nullptr);
		return found->Invoke(*entity.GetScene(), entity.GetHandle(), arguments);
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("Physics methods: Rigidbody methods through reflection")
	{
		const ComponentInfo* rigidbody = ComponentRegistry::Find("Rigidbody");
		REQUIRE(rigidbody != nullptr);
		for (const char* name : { "AddForce", "AddForceAtPosition", "AddTorque", "GetVelocity", "SetVelocity", "GetAngularVelocity", "SetAngularVelocity", "MovePosition", "MoveRotation", "Sleep", "WakeUp", "IsSleeping" })
		{
			const MethodInfo* method = rigidbody->FindMethod(name);
			REQUIRE_MESSAGE(method != nullptr, name);
			CHECK_FALSE(method->Description.empty());
		}

		PhysicsTestWorld world;
		Entity box = world.CreateDynamicBox("Box", glm::vec3(0.0f), glm::vec3(1.0f));
		RigidbodyComponent& component = box.GetComponent<RigidbodyComponent>();
		component.UseGravity = false;
		component.LinearDamping = 0.0f;
		component.AngularDamping = 0.0f;
		component.Mass = 2.0f;

		// Without a running scene the methods fail with a message.
		Result<Value> notRunning = Invoke(box, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(1.0f)) });
		REQUIRE(notRunning.IsError());
		CHECK(notRunning.GetError().find("running scene") != std::string::npos);

		world.Start();
		REQUIRE(Invoke(box, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(4.0f, 0.0f, 0.0f)), Value::String("Impulse") }).IsOk());
		Result<Value> velocity = Invoke(box, "Rigidbody", "GetVelocity");
		REQUIRE(velocity.IsOk());
		REQUIRE(velocity->GetType() == ValueType::Vec3);
		CHECK(velocity->GetVec3().x == doctest::Approx(2.0f));

		// Modes by index (3 = VelocityChange) and the default Force mode (applied over the next step).
		REQUIRE(Invoke(box, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(0.0f, 0.0f, 1.0f)), Value::Int(3) }).IsOk());
		REQUIRE(Invoke(box, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(0.0f, 120.0f, 0.0f)) }).IsOk());
		world.Step();
		const glm::vec3 after = Invoke(box, "Rigidbody", "GetVelocity")->GetVec3();
		CHECK(after.z == doctest::Approx(1.0f));
		CHECK(after.y == doctest::Approx(1.0f));

		REQUIRE(Invoke(box, "Rigidbody", "SetVelocity", { Value::Vec3(glm::vec3(0.0f)) }).IsOk());
		REQUIRE(Invoke(box, "Rigidbody", "SetAngularVelocity", { Value::Vec3(glm::vec3(0.0f, 2.0f, 0.0f)) }).IsOk());
		CHECK(Invoke(box, "Rigidbody", "GetAngularVelocity")->GetVec3().y == doctest::Approx(2.0f));
		REQUIRE(Invoke(box, "Rigidbody", "AddTorque", { Value::Vec3(glm::vec3(0.0f, 1.0f, 0.0f)), Value::String("VelocityChange") }).IsOk());
		CHECK(Invoke(box, "Rigidbody", "GetAngularVelocity")->GetVec3().y == doctest::Approx(3.0f));
		REQUIRE(Invoke(box, "Rigidbody", "AddForceAtPosition", { Value::Vec3(glm::vec3(0.0f, 0.0f, 0.0f)), Value::Vec3(glm::vec3(1.0f, 0.0f, 0.0f)), Value::String("Force") }).IsOk());

		REQUIRE(Invoke(box, "Rigidbody", "SetAngularVelocity", { Value::Vec3(glm::vec3(0.0f)) }).IsOk());
		REQUIRE(Invoke(box, "Rigidbody", "MovePosition", { Value::Vec3(glm::vec3(3.0f, 0.0f, 0.0f)) }).IsOk());
		const glm::quat yaw = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		REQUIRE(Invoke(box, "Rigidbody", "MoveRotation", { Value::Quat(yaw) }).IsOk());
		world.Step();
		const std::optional<PhysicsBodyInfo> info = world.GetPhysics().GetBodyInfo(box);
		REQUIRE(info.has_value());
		CHECK(info->Position.x == doctest::Approx(3.0f));
		CHECK(std::abs(glm::dot(info->Rotation, yaw)) == doctest::Approx(1.0f).epsilon(1e-4));

		REQUIRE(Invoke(box, "Rigidbody", "Sleep").IsOk());
		CHECK(Invoke(box, "Rigidbody", "IsSleeping")->GetBool());
		REQUIRE(Invoke(box, "Rigidbody", "WakeUp").IsOk());
		CHECK_FALSE(Invoke(box, "Rigidbody", "IsSleeping")->GetBool());

		// Invalid arguments are errors, never crashes.
		CHECK(Invoke(box, "Rigidbody", "AddForce", {}).IsError());
		CHECK(Invoke(box, "Rigidbody", "AddForce", { Value::String("up") }).IsError());
		CHECK(Invoke(box, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(1.0f)), Value::String("Sideways") }).IsError());
		CHECK(Invoke(box, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(1.0f)), Value::Int(9) }).IsError());
		CHECK(Invoke(box, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(std::numeric_limits<float>::infinity())) }).IsError());
		CHECK(Invoke(box, "Rigidbody", "GetVelocity", { Value::Int(1) }).IsError());
		CHECK(Invoke(box, "Rigidbody", "MoveRotation", { Value::Bool(true) }).IsError());

		// An entity without a body: a warning and no effect.
		PhysicsLogCapture log;
		Entity plain = world.CreateEntity("Plain", glm::vec3(0.0f));
		CHECK(Invoke(plain, "Rigidbody", "AddForce", { Value::Vec3(glm::vec3(1.0f)) }).IsOk());
		CHECK(log.Contains(LogLevel::Warning, "has no simulated rigidbody"));
	}

	TEST_CASE("Physics methods: CharacterController methods through reflection")
	{
		PhysicsTestWorld world;
		world.CreateStaticBox("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
		Entity character = world.CreateEntity("Character", glm::vec3(0.0f, 1.2f, 0.0f));
		character.AddComponent<CharacterControllerComponent>();
		world.Start();

		CHECK_FALSE(Invoke(character, "CharacterController", "IsGrounded")->GetBool());
		Result<Value> flags = Value();
		for (int i = 0; i < 30; i++)
		{
			flags = Invoke(character, "CharacterController", "Move", { Value::Vec3(glm::vec3(0.05f, -0.1f, 0.0f)), Value::Float(FixedStep) });
			REQUIRE(flags.IsOk());
		}
		REQUIRE(flags->GetType() == ValueType::Int);
		CHECK((flags->GetInt() & static_cast<int64_t>(CollisionFlags::Below)) != 0);
		CHECK(Invoke(character, "CharacterController", "IsGrounded")->GetBool());
		CHECK(Invoke(character, "CharacterController", "GetVelocity")->GetVec3().x == doctest::Approx(3.0f).epsilon(0.05));
		CHECK(character.GetTransform().Translation.x == doctest::Approx(1.5f).epsilon(0.05));

		// Without a time step the last frame time is used.
		CHECK(Invoke(character, "CharacterController", "Move", { Value::Vec3(glm::vec3(0.0f, -0.01f, 0.0f)) }).IsOk());
		CHECK(Invoke(character, "CharacterController", "Move", { Value::Vec3(glm::vec3(0.0f)), Value::Float(-1.0) }).IsError());
		CHECK(Invoke(character, "CharacterController", "Move", {}).IsError());
	}

	TEST_CASE("Physics wireframes: entities' colliders by kind")
	{
		ScopedFakeMeshProvider meshes;
		PhysicsTestWorld world;
		Entity solid = world.CreateStaticBox("Solid", glm::vec3(0.0f), glm::vec3(1.0f));
		Entity trigger = world.CreateEntity("Trigger", glm::vec3(5.0f, 0.0f, 0.0f));
		trigger.AddComponent<SphereColliderComponent>().IsTrigger = true;
		Entity broken = world.CreateEntity("Broken", glm::vec3(10.0f, 0.0f, 0.0f));
		broken.GetTransform().Scale = glm::vec3(1.0f, 0.0f, 1.0f);
		broken.AddComponent<CapsuleColliderComponent>();
		Entity mesh = world.CreateEntity("Mesh", glm::vec3(15.0f, 0.0f, 0.0f));
		mesh.AddComponent<MeshColliderComponent>().Mesh = ScopedFakeMeshProvider::FloorMesh;
		Entity hull = world.CreateEntity("Hull", glm::vec3(20.0f, 0.0f, 0.0f));
		MeshColliderComponent& hullCollider = hull.AddComponent<MeshColliderComponent>();
		hullCollider.Mesh = ScopedFakeMeshProvider::CubeMesh;
		hullCollider.Convex = true;
		Entity inactive = world.CreateStaticBox("Inactive", glm::vec3(25.0f, 0.0f, 0.0f), glm::vec3(1.0f));
		inactive.GetComponent<EntityInfoComponent>().Active = false;

		ColliderWireframes lines;
		AppendColliderWireframes(solid, lines, 16);
		CHECK(lines.Solid.size() == 12);
		AppendColliderWireframes(trigger, lines, 16);
		CHECK(lines.Trigger.size() == 48);
		AppendColliderWireframes(broken, lines, 16);
		CHECK(lines.Invalid.size() > 0);
		lines.Clear();
		AppendColliderWireframes(mesh, lines, 16);
		CHECK(lines.Solid.size() == 5);
		lines.Clear();
		AppendColliderWireframes(hull, lines, 16);
		// A cube's hull: 12 edges between its 8 corners.
		CHECK(lines.Solid.size() == 12);

		lines.Clear();
		AppendSceneColliderWireframes(world.GetScene(), lines, 16);
		CHECK(lines.Solid.size() == 12 + 5 + 12);
		CHECK(lines.Trigger.size() == 48);
	}
}
