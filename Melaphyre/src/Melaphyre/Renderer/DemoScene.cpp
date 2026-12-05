#include "mppch.h"
#include "DemoScene.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/quaternion.hpp>

namespace Melaphyre {

	namespace {

		AssetHandle AddMaterial(const MaterialProperties& properties, std::string name)
		{
			return AssetManager::AddMemoryAsset(CreateRef<Material>(properties, std::move(name)));
		}

		Entity AddRenderer(Scene& scene, const std::string& name, AssetHandle mesh, AssetHandle material, const glm::vec3& position, const glm::vec3& scale = glm::vec3(1.0f))
		{
			Entity entity = scene.CreateEntity(name);
			entity.GetTransform().Translation = position;
			entity.GetTransform().Scale = scale;
			MeshRendererComponent& renderer = entity.AddComponent<MeshRendererComponent>();
			renderer.Mesh = mesh;
			renderer.Materials.push_back(material);
			return entity;
		}

		glm::quat Facing(const glm::vec3& direction)
		{
			const glm::vec3 forward = glm::normalize(direction);
			const glm::vec3 up = std::abs(forward.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
			return glm::quatLookAtRH(forward, up);
		}

	}

	Ref<Scene> CreateRendererDemoScene()
	{
		Ref<Scene> scene = CreateRef<Scene>("Renderer Demo");

		Entity camera = scene->CreateEntity("Main Camera");
		camera.GetTransform().Translation = glm::vec3(0.0f, 3.2f, 9.0f);
		camera.GetTransform().SetRotation(Facing(glm::vec3(0.0f, 1.0f, 0.0f) - glm::vec3(0.0f, 3.2f, 9.0f)));
		camera.AddComponent<CameraComponent>();

		Entity sky = scene->CreateEntity("Sky");
		SkyLightComponent& skyLight = sky.AddComponent<SkyLightComponent>();
		skyLight.Environment = BuiltinAssets::DefaultSky;
		skyLight.Intensity = 0.6f;

		Entity post = scene->CreateEntity("Post Processing");
		PostProcessComponent& postProcess = post.AddComponent<PostProcessComponent>();
		postProcess.Tonemapper = TonemapperType::AgX;
		postProcess.Exposure = -0.6f;

		Entity sun = scene->CreateEntity("Sun");
		sun.GetTransform().SetRotation(Facing(glm::vec3(-0.45f, -0.8f, -0.4f)));
		LightComponent& sunLight = sun.AddComponent<LightComponent>();
		sunLight.Intensity = 2.5f;
		sunLight.Color = glm::vec3(1.0f, 0.95f, 0.88f);

		Entity point = scene->CreateEntity("Point Light");
		point.GetTransform().Translation = glm::vec3(-3.5f, 1.2f, 2.0f);
		LightComponent& pointLight = point.AddComponent<LightComponent>();
		pointLight.Type = LightType::Point;
		pointLight.Color = glm::vec3(1.0f, 0.55f, 0.25f);
		pointLight.Intensity = 6.0f;
		pointLight.Range = 6.0f;

		Entity spot = scene->CreateEntity("Spot Light");
		spot.GetTransform().Translation = glm::vec3(3.5f, 4.0f, 2.5f);
		spot.GetTransform().SetRotation(Facing(glm::vec3(3.0f, 0.0f, 0.5f) - glm::vec3(3.5f, 4.0f, 2.5f)));
		LightComponent& spotLight = spot.AddComponent<LightComponent>();
		spotLight.Type = LightType::Spot;
		spotLight.Color = glm::vec3(0.45f, 0.65f, 1.0f);
		spotLight.Intensity = 25.0f;
		spotLight.Range = 9.0f;

		MaterialProperties groundProperties;
		groundProperties.BaseColor = glm::vec4(0.55f, 0.55f, 0.52f, 1.0f);
		groundProperties.Roughness = 0.85f;
		AddRenderer(*scene, "Ground", BuiltinAssets::Plane, AddMaterial(groundProperties, "Demo Ground"), glm::vec3(0.0f), glm::vec3(3.0f, 1.0f, 3.0f));

		// Metallic along x, roughness along z.
		constexpr int Columns = 5;
		constexpr int Rows = 3;
		for (int row = 0; row < Rows; row++)
		{
			for (int column = 0; column < Columns; column++)
			{
				MaterialProperties properties;
				properties.BaseColor = glm::vec4(0.9f, 0.25f, 0.2f, 1.0f);
				properties.Metallic = static_cast<float>(column) / static_cast<float>(Columns - 1);
				properties.Roughness = 0.1f + 0.8f * static_cast<float>(row) / static_cast<float>(Rows - 1);
				const glm::vec3 position(static_cast<float>(column - Columns / 2) * 1.3f, 0.5f, static_cast<float>(row - Rows / 2) * 1.3f);
				AddRenderer(*scene, fmt::format("Sphere {}x{}", column, row), BuiltinAssets::Sphere, AddMaterial(properties, "Demo Sphere"), position);
			}
		}

		MaterialProperties cubeProperties;
		cubeProperties.BaseColor = glm::vec4(0.25f, 0.45f, 0.85f, 1.0f);
		cubeProperties.Roughness = 0.35f;
		Entity cube = AddRenderer(*scene, "Cube", BuiltinAssets::Cube, AddMaterial(cubeProperties, "Demo Cube"), glm::vec3(-4.6f, 0.75f, -1.0f), glm::vec3(1.5f));
		cube.GetTransform().SetRotationEuler(glm::vec3(0.0f, 30.0f, 0.0f));

		MaterialProperties glassProperties;
		glassProperties.BaseColor = glm::vec4(0.75f, 0.9f, 1.0f, 0.35f);
		glassProperties.Roughness = 0.05f;
		glassProperties.AlphaMode = MaterialAlphaMode::Blend;
		AddRenderer(*scene, "Glass Sphere", BuiltinAssets::Sphere, AddMaterial(glassProperties, "Demo Glass"), glm::vec3(4.6f, 0.9f, -0.5f), glm::vec3(1.8f));

		MaterialProperties emissiveProperties;
		emissiveProperties.BaseColor = glm::vec4(0.05f, 0.05f, 0.05f, 1.0f);
		emissiveProperties.Emissive = glm::vec3(1.0f, 0.75f, 0.3f);
		emissiveProperties.EmissiveIntensity = 8.0f;
		AddRenderer(*scene, "Lamp", BuiltinAssets::Sphere, AddMaterial(emissiveProperties, "Demo Lamp"), glm::vec3(-3.5f, 1.2f, 2.0f), glm::vec3(0.25f));

		Entity title = scene->CreateEntity("Title");
		TextRendererComponent& titleText = title.AddComponent<TextRendererComponent>();
		titleText.Text = "Melaphyre";
		titleText.FontSize = 40.0f;
		titleText.Anchor = TextAnchor::TopCenter;
		titleText.Alignment = TextAlignment::Center;
		titleText.Offset = glm::vec2(0.0f, 16.0f);

		Entity sign = scene->CreateEntity("Sign");
		sign.GetTransform().Translation = glm::vec3(0.0f, 2.6f, -2.5f);
		TextRendererComponent& signText = sign.AddComponent<TextRendererComponent>();
		signText.Text = "Metallic: left to right\nRoughness: back to front";
		signText.FontSize = 40.0f;
		signText.Space = TextSpace::World;
		signText.Anchor = TextAnchor::Center;
		signText.Alignment = TextAlignment::Center;
		signText.Color = glm::vec4(1.0f, 0.95f, 0.85f, 1.0f);

		scene->UpdateWorldTransforms();
		return scene;
	}

}
