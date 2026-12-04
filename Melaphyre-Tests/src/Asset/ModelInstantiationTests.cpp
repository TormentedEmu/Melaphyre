#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <glm/gtc/matrix_access.hpp>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

TEST_SUITE("Asset")
{
	TEST_CASE("ModelInstantiator: entities, transforms, mesh renderers, cameras and lights")
	{
		DirectImport import(GetSyntheticGltf("hierarchy.gltf"));
		import.GetSettings().Set("ImportCameras", Value::Bool(true));
		import.GetSettings().Set("ImportLights", Value::Bool(true));
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);

		Scene scene("Test");
		Entity parent = scene.CreateEntity("Parent");
		Entity root = ModelInstantiator::Instantiate(scene, *model, parent);
		REQUIRE(root);
		CHECK(root.GetName() == "hierarchy");
		CHECK(scene.GetEntityCount() == 6); // parent, model root, four nodes
		CHECK(scene.IsDescendantOf(root, parent));

		Entity gltfRoot = scene.FindEntityByName("Root");
		Entity child = scene.FindEntityByName("Child");
		REQUIRE(gltfRoot);
		REQUIRE(child);
		CHECK(scene.IsDescendantOf(child, gltfRoot));
		CHECK(gltfRoot.GetTransform().Translation == glm::vec3(1, 2, 3));

		const MeshRendererComponent& renderer = child.GetComponent<MeshRendererComponent>();
		CHECK(renderer.Mesh == import.GetHandle("Mesh0"));
		CHECK(renderer.Materials == std::vector<AssetHandle>{ import.GetHandle("Material0") });
		CHECK(renderer.CastShadows);

		// World transform: the child's mirrored scale gives a negative determinant.
		const glm::mat4 world = scene.GetWorldTransform(child);
		CHECK(glm::determinant(glm::mat3(world)) < 0.0f);
		const glm::vec3 worldPosition = glm::vec3(glm::column(world, 3));
		// Root: translate (1, 2, 3), rotate 90 degrees about Y, scale 2; the child sits at (0, 1, 0) in it.
		CHECK(glm::all(glm::epsilonEqual(worldPosition, glm::vec3(1, 4, 3), 1e-4f)));

		Entity camera = scene.FindEntityByName("Camera");
		REQUIRE(camera.HasComponent<CameraComponent>());
		CHECK_FALSE(camera.GetComponent<CameraComponent>().Primary);
		CHECK(camera.GetComponent<CameraComponent>().FieldOfView == doctest::Approx(45.0f));
		Entity light = scene.FindEntityByName("Light");
		REQUIRE(light.HasComponent<LightComponent>());
		CHECK(light.GetComponent<LightComponent>().Type == LightType::Spot);
		CHECK(light.GetComponent<LightComponent>().Intensity == 100.0f);

		// The instance serializes like any other entities (handles, no model link).
		const std::string text = SceneSerializer::Serialize(scene);
		CHECK(text.find(std::to_string(static_cast<uint64_t>(import.GetHandle("Mesh0")))) != std::string::npos);

		// Without a parent the model root is a scene root.
		Scene other("Other");
		Entity standalone = ModelInstantiator::Instantiate(other, *model);
		CHECK(other.GetRootEntities() == std::vector<UUID>{ standalone.GetUUID() });
	}

	TEST_CASE("ModelInstantiator: an empty model gives a lone root entity")
	{
		Model empty(ModelDescription(), "Empty");
		Scene scene("Test");
		Entity root = ModelInstantiator::Instantiate(scene, empty);
		REQUIRE(root);
		CHECK(scene.GetEntityCount() == 1);
		CHECK(root.GetName() == "Empty");
	}
}
