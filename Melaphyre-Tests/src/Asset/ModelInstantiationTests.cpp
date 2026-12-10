#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Asset/StaticMesh.h"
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

	TEST_CASE("Model import: MaxTriangles and LODLevels reduce meshes, and placed models get LOD groups")
	{
		const std::filesystem::path file = GetKhronosModel("NormalTangentMirrorTest/glTF-Binary/NormalTangentMirrorTest.glb");
		DirectImport import(file);
		REQUIRE(import.UpdateSubAssets().IsOk());
		const Ref<StaticMesh> full = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(full);
		const uint32_t triangles = full->GetMeshData().GetTriangleCount();
		REQUIRE(triangles > 400);
		const size_t plainSubAssets = import.GetSubAssets().size();
		CHECK(static_cast<uint64_t>(import.GetHandle("Mesh0@LOD1")) == 0);
		CHECK_FALSE(import.ImportAs<StaticMesh>("Mesh0@LOD1"));

		const AssetHandle mesh0 = import.GetHandle("Mesh0");
		import.GetSettings().Set("MaxTriangles", Value::Int(400));
		import.GetSettings().Set("LODLevels", Value::Int(2));
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.GetHandle("Mesh0") == mesh0); // references to the mesh stay
		CHECK(import.GetSubAssets().size() > plainSubAssets);
		const Ref<StaticMesh> limited = import.ImportAs<StaticMesh>("Mesh0");
		const Ref<StaticMesh> first = import.ImportAs<StaticMesh>("Mesh0@LOD1");
		const Ref<StaticMesh> second = import.ImportAs<StaticMesh>("Mesh0@LOD2");
		REQUIRE(limited);
		REQUIRE(first);
		REQUIRE(second);
		CHECK(limited->GetMeshData().GetTriangleCount() <= 440);
		CHECK(first->GetMeshData().GetTriangleCount() < limited->GetMeshData().GetTriangleCount());
		CHECK(second->GetMeshData().GetTriangleCount() < first->GetMeshData().GetTriangleCount());
		CHECK(limited->GetSubmeshes().size() == full->GetSubmeshes().size());
		CHECK_FALSE(import.ImportAs<StaticMesh>("Mesh0@LOD3")); // only the levels the settings ask for

		const Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		Scene scene("Test");
		const Entity root = ModelInstantiator::Instantiate(scene, *model);
		const ModelNode* node = nullptr;
		for (const ModelNode& candidate : model->GetDescription().Nodes)
		{
			if (candidate.Mesh == mesh0)
				node = &candidate;
		}
		REQUIRE(node);
		CHECK(node->LODMeshes == std::vector<AssetHandle>{ import.GetHandle("Mesh0@LOD1"), import.GetHandle("Mesh0@LOD2") });
		const Entity group = scene.FindEntityByName(node->Name);
		REQUIRE(group);
		CHECK(scene.IsDescendantOf(group, root));
		CHECK_FALSE(group.HasComponent<MeshRendererComponent>());
		REQUIRE(group.HasComponent<LODGroupComponent>());
		const LODGroupComponent& lods = group.GetComponent<LODGroupComponent>();
		REQUIRE(lods.Levels.size() == 3);
		const std::vector<AssetHandle> meshes = { mesh0, node->LODMeshes[0], node->LODMeshes[1] };
		for (size_t level = 0; level < 3; level++)
		{
			CAPTURE(level);
			REQUIRE(lods.Levels[level].Renderers.size() == 1);
			const Entity renderer = scene.GetEntityByUUID(lods.Levels[level].Renderers[0]);
			REQUIRE(renderer);
			CHECK(renderer.GetName() == fmt::format("{}_LOD{}", node->Name, level));
			CHECK(renderer.GetComponent<MeshRendererComponent>().Mesh == meshes[level]);
			CHECK(renderer.GetComponent<MeshRendererComponent>().Materials == node->Materials);
		}
	}

	TEST_CASE("Model import: skinned meshes and FBX files have generated LOD levels too")
	{
		DirectImport skinned(GetSyntheticGltf("skinned.gltf"));
		skinned.GetSettings().Set("LODLevels", Value::Int(1));
		REQUIRE(skinned.UpdateSubAssets().IsOk());
		const Ref<Model> model = skinned.ImportAs<Model>();
		REQUIRE(model);
		const Ref<StaticMesh> level = skinned.ImportAs<StaticMesh>("Mesh0@LOD1");
		REQUIRE(level);
		CHECK(level->GetMeshData().IsSkinned());

		Scene scene("Test");
		static_cast<void>(ModelInstantiator::Instantiate(scene, *model));
		size_t renderers = 0;
		std::vector<UUID> bones;
		for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
		{
			if (!entity.HasComponent<SkinnedMeshRendererComponent>())
				continue;
			const SkinnedMeshRendererComponent& renderer = entity.GetComponent<SkinnedMeshRendererComponent>();
			CHECK(renderer.Skeleton == skinned.GetHandle("Skeleton0"));
			CHECK_FALSE(renderer.Bones.empty());
			if (!bones.empty())
				CHECK(renderer.Bones == bones); // every level moves with the same joints
			bones = renderer.Bones;
			renderers++;
		}
		CHECK(renderers == 2);

		DirectImport fbx(GetTestAssetsDirectory() / "Synthetic" / "FBX" / "cube_zup_cm.fbx");
		fbx.GetSettings().Set("LODLevels", Value::Int(1));
		REQUIRE(fbx.UpdateSubAssets().IsOk());
		const Ref<StaticMesh> box = fbx.ImportAs<StaticMesh>("Mesh0@LOD1");
		REQUIRE(box);
		CHECK(box->GetMeshData().GetTriangleCount() <= 12);
		REQUIRE(fbx.ImportAs<Model>());
		CHECK(fbx.ImportAs<Model>()->GetDescription().Nodes[0].LODMeshes == std::vector<AssetHandle>{ fbx.GetHandle("Mesh0@LOD1") });
	}

	TEST_CASE("Asset references: a model with generated LOD levels still stands for its only mesh")
	{
		TestProject project;
		project.Copy(GetKhronosModel("Box/glTF-Binary/Box.glb"), "Assets/Box.glb");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle handle = *manager->ResolveReference("Assets/Box.glb");
		const Result<AssetHandle> before = manager->ResolveReference("Assets/Box.glb", AssetType::StaticMesh);
		REQUIRE(before.IsOk());
		ImportSettings settings = manager->GetRegistry().FindRecord(handle)->Settings;
		settings.Set("LODLevels", Value::Int(2));
		REQUIRE(manager->SetImportSettings(handle, settings).IsOk());
		REQUIRE(manager->GetRegistry().FindRecord(handle)->FindSubAsset("Mesh0@LOD2") != nullptr);
		const Result<AssetHandle> after = manager->ResolveReference("Assets/Box.glb", AssetType::StaticMesh);
		REQUIRE(after.IsOk());
		CHECK(*after == *before);
		CHECK(manager->ResolveReference("Assets/Box.glb#Mesh0@LOD1", AssetType::StaticMesh).IsOk());
	}
}
