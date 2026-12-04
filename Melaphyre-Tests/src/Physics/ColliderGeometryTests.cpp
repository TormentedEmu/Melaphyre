#include <doctest/doctest.h>

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/ColliderGeometry.h"
#include "Melaphyre/Physics/CollisionMatrix.h"
#include "Melaphyre/Physics/Jolt/JoltLayers.h"

#include <glm/gtc/matrix_transform.hpp>

using namespace Melaphyre;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float epsilon = 1e-5f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(epsilon)));
	}

	glm::vec3 MinPoint(const std::vector<WireLine>& lines)
	{
		glm::vec3 result(std::numeric_limits<float>::max());
		for (const WireLine& line : lines)
			result = glm::min(result, glm::min(line.Start, line.End));
		return result;
	}

	glm::vec3 MaxPoint(const std::vector<WireLine>& lines)
	{
		glm::vec3 result(std::numeric_limits<float>::lowest());
		for (const WireLine& line : lines)
			result = glm::max(result, glm::max(line.Start, line.End));
		return result;
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("ColliderGeometry: box dimensions follow Unity's scale rules")
	{
		BoxColliderComponent box;
		box.Size = glm::vec3(1.0f, 2.0f, 3.0f);
		box.Center = glm::vec3(1.0f, 1.0f, 1.0f);

		const EffectiveCollider scaled = ComputeEffectiveCollider(box, glm::vec3(2.0f, -1.0f, 0.5f));
		CHECK(scaled.Valid);
		CHECK(scaled.Problem == nullptr);
		CHECK(Near(scaled.HalfExtents, glm::vec3(1.0f, 1.0f, 0.75f)));
		// The center offset keeps the sign of the scale (mirroring moves it).
		CHECK(Near(scaled.Center, glm::vec3(2.0f, -1.0f, 0.5f)));
		CHECK(scaled.ConvexRadius == doctest::Approx(DefaultConvexRadius));

		// Small boxes keep their corners: the convex radius is a fifth of the smallest half extent.
		box.Size = glm::vec3(0.1f);
		CHECK(ComputeEffectiveCollider(box, glm::vec3(1.0f)).ConvexRadius == doctest::Approx(0.01f));

		// A zero scale component makes a flat box, not an invalid one.
		const EffectiveCollider flat = ComputeEffectiveCollider(box, glm::vec3(1.0f, 0.0f, 1.0f));
		CHECK(flat.Valid);
		CHECK(flat.HalfExtents.y == 0.0f);
		CHECK(flat.ConvexRadius == 0.0f);

		// Negative sizes are clamped and reported.
		box.Size = glm::vec3(-1.0f, 1.0f, 1.0f);
		const EffectiveCollider negative = ComputeEffectiveCollider(box, glm::vec3(1.0f));
		CHECK(negative.Valid);
		CHECK(negative.Problem != nullptr);
		CHECK(negative.HalfExtents.x == 0.0f);

		box.Size = glm::vec3(std::numeric_limits<float>::quiet_NaN());
		CHECK_FALSE(ComputeEffectiveCollider(box, glm::vec3(1.0f)).Valid);
	}

	TEST_CASE("ColliderGeometry: sphere and capsule dimensions")
	{
		SphereColliderComponent sphere;
		sphere.Radius = 0.5f;
		CHECK(ComputeEffectiveCollider(sphere, glm::vec3(1.0f, 3.0f, -2.0f)).Radius == doctest::Approx(1.5f));
		const EffectiveCollider zero = ComputeEffectiveCollider(sphere, glm::vec3(1.0f, 0.0f, 1.0f));
		CHECK_FALSE(zero.Valid);
		CHECK(zero.Problem != nullptr);
		sphere.Radius = 0.0f;
		CHECK_FALSE(ComputeEffectiveCollider(sphere, glm::vec3(1.0f)).Valid);

		CapsuleColliderComponent capsule;
		capsule.Radius = 0.5f;
		capsule.Height = 2.0f;
		const EffectiveCollider tall = ComputeEffectiveCollider(capsule, glm::vec3(1.0f, 3.0f, 1.0f));
		CHECK(tall.Radius == doctest::Approx(0.5f));
		CHECK(tall.HalfCylinderHeight == doctest::Approx(2.5f));
		// Radius from X and Z only; a capsule shorter than its diameter collapses into a sphere.
		const EffectiveCollider wide = ComputeEffectiveCollider(capsule, glm::vec3(2.0f, 1.0f, 1.0f));
		CHECK(wide.Radius == doctest::Approx(1.0f));
		CHECK(wide.HalfCylinderHeight == 0.0f);

		CharacterControllerComponent controller;
		controller.Center = glm::vec3(0.0f, 1.0f, 0.0f);
		const EffectiveCollider character = ComputeEffectiveCharacter(controller, glm::vec3(1.0f, -2.0f, 1.0f));
		CHECK(character.Valid);
		// The character capsule is never mirrored.
		CHECK(Near(character.Center, glm::vec3(0.0f, 2.0f, 0.0f)));
		CHECK(character.HalfCylinderHeight == doctest::Approx(1.5f));

		MeshColliderComponent mesh;
		CHECK(ComputeEffectiveCollider(mesh, glm::vec3(1.0f, -1.0f, 2.0f)).Valid);
		CHECK_FALSE(ComputeEffectiveCollider(mesh, glm::vec3(1.0f, 0.0f, 1.0f)).Valid);
	}

	TEST_CASE("ColliderGeometry: decomposing degenerate transforms keeps the rotation")
	{
		const glm::quat yaw = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		const glm::mat4 world = Math::ComposeTransform(glm::vec3(1.0f, 2.0f, 3.0f), yaw, glm::vec3(2.0f, 0.0f, 3.0f));
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(world, position, rotation, scale);
		CHECK(Near(position, glm::vec3(1.0f, 2.0f, 3.0f)));
		CHECK(Near(scale, glm::vec3(2.0f, 0.0f, 3.0f)));
		CHECK(std::abs(glm::dot(rotation, yaw)) == doctest::Approx(1.0f));

		glm::mat4 broken(1.0f);
		broken[3][0] = std::numeric_limits<float>::infinity();
		DecomposeColliderTransform(broken, position, rotation, scale);
		CHECK(Math::IsFinite(position));
		CHECK(Near(scale, glm::vec3(1.0f)));
	}

	TEST_CASE("ColliderGeometry: wireframes have the documented lines and extents")
	{
		const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f));

		std::vector<WireLine> box;
		BoxColliderComponent boxCollider;
		boxCollider.Size = glm::vec3(1.0f, 2.0f, 4.0f);
		AppendBoxCollider(boxCollider, world, box);
		CHECK(box.size() == 12);
		CHECK(Near(MinPoint(box), glm::vec3(9.5f, -1.0f, -2.0f)));
		CHECK(Near(MaxPoint(box), glm::vec3(10.5f, 1.0f, 2.0f)));

		std::vector<WireLine> sphere;
		SphereColliderComponent sphereCollider;
		AppendSphereCollider(sphereCollider, glm::scale(world, glm::vec3(2.0f)), 16, sphere);
		CHECK(sphere.size() == 3 * 16);
		CHECK(Near(MinPoint(sphere), glm::vec3(9.0f, -1.0f, -1.0f), 1e-4f));
		CHECK(Near(MaxPoint(sphere), glm::vec3(11.0f, 1.0f, 1.0f), 1e-4f));

		std::vector<WireLine> capsule;
		CapsuleColliderComponent capsuleCollider;
		AppendCapsuleCollider(capsuleCollider, world, 16, capsule);
		CHECK(capsule.size() == 2 * 16 + 4 * 8 + 4);
		CHECK(MinPoint(capsule).y == doctest::Approx(-1.0f));
		CHECK(MaxPoint(capsule).y == doctest::Approx(1.0f));

		// The character capsule stays upright on a rotated entity.
		std::vector<WireLine> character;
		CharacterControllerComponent controller;
		const glm::mat4 tilted = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
		AppendCharacterController(controller, tilted, 16, character);
		CHECK(MaxPoint(character).y == doctest::Approx(1.0f));
		CHECK(MaxPoint(character).x == doctest::Approx(0.5f));

		// A two-triangle quad has five unique edges.
		const std::vector<uint32_t> indices = { 0, 1, 2, 0, 2, 3, 0, 1, 99 };
		const std::vector<MeshEdge> edges = BuildUniqueEdges(indices, 4);
		CHECK(edges.size() == 5);
		const std::vector<glm::vec3> positions = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f } };
		std::vector<WireLine> mesh;
		AppendMeshEdges(positions, edges, glm::scale(world, glm::vec3(2.0f)), mesh);
		CHECK(mesh.size() == 5);
		CHECK(Near(MaxPoint(mesh), glm::vec3(12.0f, 0.0f, 2.0f)));
	}

	TEST_CASE("CollisionMatrix: symmetric, all layers collide by default")
	{
		CollisionMatrix matrix;
		CHECK(matrix.Collides(0, 31));
		matrix.SetCollides(3, 7, false);
		CHECK_FALSE(matrix.Collides(3, 7));
		CHECK_FALSE(matrix.Collides(7, 3));
		CHECK(matrix.Collides(3, 3));
		CHECK_FALSE(matrix.Collides(32, 0));
		matrix.SetCollides(40, 0, false); // ignored

		PhysicsSettings settings;
		settings.CollisionMasks[2] &= ~(1u << 5); // one direction only
		const CollisionMatrix loaded = CollisionMatrix::FromSettings(settings);
		CHECK_FALSE(loaded.Collides(2, 5));
		CHECK_FALSE(loaded.Collides(5, 2));
		CHECK(loaded.Collides(2, 4));
	}

	TEST_CASE("JoltLayers: object layers encode the user layer and the body class")
	{
		for (uint32_t layer = 0; layer < PhysicsLayerCount; layer++)
		{
			for (BodyClass bodyClass : { BodyClass::Static, BodyClass::Moving, BodyClass::StaticSensor })
			{
				const JPH::ObjectLayer encoded = MakeObjectLayer(layer, bodyClass);
				CHECK(GetUserLayer(encoded) == layer);
				CHECK(GetBodyClass(encoded) == bodyClass);
			}
		}

		CollisionMatrix matrix;
		matrix.SetCollides(1, 2, false);
		const JoltObjectLayerPairFilter pairs(matrix);
		const auto stat = [](uint32_t layer) { return MakeObjectLayer(layer, BodyClass::Static); };
		const auto moving = [](uint32_t layer) { return MakeObjectLayer(layer, BodyClass::Moving); };
		const auto sensor = [](uint32_t layer) { return MakeObjectLayer(layer, BodyClass::StaticSensor); };
		CHECK_FALSE(pairs.ShouldCollide(stat(0), stat(0)));
		CHECK_FALSE(pairs.ShouldCollide(stat(0), sensor(0)));
		CHECK_FALSE(pairs.ShouldCollide(sensor(0), sensor(0)));
		CHECK(pairs.ShouldCollide(moving(0), stat(0)));
		CHECK(pairs.ShouldCollide(sensor(0), moving(0)));
		CHECK(pairs.ShouldCollide(moving(0), moving(0)));
		CHECK_FALSE(pairs.ShouldCollide(moving(1), stat(2)));
		CHECK_FALSE(pairs.ShouldCollide(stat(2), moving(1)));

		const JoltObjectVsBroadPhaseLayerFilter trees;
		CHECK(trees.ShouldCollide(moving(0), BroadPhaseLayers::NonMoving));
		CHECK(trees.ShouldCollide(moving(0), BroadPhaseLayers::StaticSensor));
		CHECK_FALSE(trees.ShouldCollide(stat(0), BroadPhaseLayers::NonMoving));
		CHECK_FALSE(trees.ShouldCollide(sensor(0), BroadPhaseLayers::StaticSensor));
		CHECK(trees.ShouldCollide(sensor(0), BroadPhaseLayers::Moving));
	}
}
