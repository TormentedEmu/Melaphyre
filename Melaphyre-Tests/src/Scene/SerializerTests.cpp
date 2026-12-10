#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "TestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Networking/NetworkComponents.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/SceneSerializer.h"
#include "Melaphyre/UI/UIComponents.h"

#include <nlohmann/json.hpp>
#include <spdlog/fmt/fmt.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace Melaphyre;

namespace {

	class PathResolver : public IAssetReferenceResolver
	{
	public:
		std::optional<AssetHandle> Resolve(std::string_view reference, AssetType) const override
		{
			if (reference == "Builtin/Cube")
				return AssetHandle(1);
			if (reference == "Assets/Materials/Wood.mat")
				return AssetHandle(5000);
			return std::nullopt;
		}
	};

	// A scene that uses every user-facing component with non-default values.
	Ref<Scene> BuildFullScene()
	{
		Ref<Scene> scene = CreateRef<Scene>("Everything");
		Entity camera = scene->CreateEntity("Main Camera");
		camera.GetComponent<EntityInfoComponent>().Tag = "MainCamera";
		camera.GetTransform().Translation = { 0, 2, 8 };
		camera.GetTransform().SetRotationEuler({ -10, 0, 0 });
		auto& cameraComponent = camera.AddComponent<CameraComponent>();
		cameraComponent.FieldOfView = 70.0f;
		cameraComponent.Projection = ProjectionType::Orthographic;
		camera.AddComponent<AudioListenerComponent>().Volume = 0.8f;
		camera.AddComponent<PostProcessComponent>().Tonemapper = TonemapperType::AgX;

		Entity sun = scene->CreateEntity("Sun");
		sun.AddComponent<LightComponent>().Intensity = 3.5f;
		sun.AddComponent<SkyLightComponent>().Environment = UUID(31);
		sun.AddComponent<FogComponent>().Density = 0.5f;
		auto& sprite = sun.AddComponent<SpriteRendererComponent>();
		sprite.Sprite = UUID(49);
		sprite.FlipX = true;
		sprite.DrawMode = SpriteDrawMode::Sliced;
		sprite.Size = { 3.0f, 2.0f };
		sprite.OrderInLayer = -4;

		Entity crate = scene->CreateEntity("Crate");
		crate.GetTransform().Scale = { 1, 2, 0.5f };
		auto& renderer = crate.AddComponent<MeshRendererComponent>();
		renderer.Mesh = UUID(1);
		renderer.Materials = { UUID(5000), UUID(0) };
		crate.AddComponent<BoxColliderComponent>().Size = { 1, 2, 0.5f };
		auto& rigidbody = crate.AddComponent<RigidbodyComponent>();
		rigidbody.Mass = 12.5f;
		rigidbody.FreezeRotation = glm::bvec3(true, false, true);
		crate.AddComponent<AudioSourceComponent>().Loop = true;
		auto& hinge = crate.AddComponent<HingeJointComponent>();
		hinge.Axis = { 0.0f, 1.0f, 0.0f };
		hinge.UseMotor = true;
		hinge.MotorTargetVelocity = 45.0f;
		hinge.BreakTorque = 250.0f;
		crate.AddComponent<FixedJointComponent>().Anchor = { 0.0f, 1.0f, 0.0f };
		auto& sliderJoint = crate.AddComponent<SliderJointComponent>();
		sliderJoint.UseLimits = true;
		sliderJoint.MaxDistance = 2.5f;
		crate.AddComponent<DistanceJointComponent>().MaxDistance = 3.0f;
		crate.AddComponent<PointJointComponent>().EnableCollision = true;
		crate.AddComponent<SwingTwistJointComponent>().PlaneConeAngle = 20.0f;
		auto& surface = crate.AddComponent<NavMeshSurfaceComponent>();
		surface.UseGeometry = NavMeshGeometry::RenderMeshes;
		surface.AgentRadius = 0.3f;
		surface.IncludeLayers = 5;
		auto& agent = crate.AddComponent<NavMeshAgentComponent>();
		agent.Speed = 6.0f;
		agent.UpdatePosition = false;
		agent.RemainingDistance = 4.0f; // runtime state: never saved

		Entity child = scene->CreateEntity("Handle", crate);
		child.AddComponent<SphereColliderComponent>().Radius = 0.25f;
		child.AddComponent<CapsuleColliderComponent>().Height = 1.5f;
		child.AddComponent<MeshColliderComponent>().Convex = true;
		child.AddComponent<CharacterControllerComponent>().StepHeight = 0.4f;
		child.AddComponent<TextRendererComponent>().Text = "Hello: \"world\"\nline 2";

		ScriptEntry script;
		script.Script = UUID(777);
		script.Properties.Set("speed", Value::Float(4.5));
		script.Properties.Set("target", Value::Entity(child.GetUUID()));
		script.Properties.Set("name", Value::String("42"));
		crate.AddComponent<ScriptComponent>().Scripts.push_back(script);

		Entity canvas = scene->CreateEntity("Canvas");
		auto& canvasComponent = canvas.AddComponent<CanvasComponent>();
		canvasComponent.SortOrder = 3;
		canvasComponent.ScreenMatchMode = CanvasScreenMatchMode::Expand;
		canvas.AddComponent<RectTransformComponent>().Pivot = { 0.0f, 0.0f };
		canvas.AddComponent<VerticalLayoutGroupComponent>().Spacing = 12.0f;
		Entity panel = scene->CreateEntity("Panel", canvas);
		auto& panelRect = panel.AddComponent<RectTransformComponent>();
		panelRect.AnchorMax = { 1.0f, 0.25f };
		panelRect.Rotation = 15.0f;
		auto& image = panel.AddComponent<ImageComponent>();
		image.Sprite = UUID(49);
		image.Type = ImageType::Filled;
		image.FillMethod = ImageFillMethod::Radial360;
		image.FillAmount = 0.25f;
		panel.AddComponent<RectMaskComponent>().Padding = { 1.0f, 2.0f, 3.0f, 4.0f };
		panel.AddComponent<HorizontalLayoutGroupComponent>().ChildAlignment = UIAlignment::LowerRight;
		panel.AddComponent<GridLayoutGroupComponent>().Constraint = GridConstraint::FixedRowCount;
		panel.AddComponent<LayoutElementComponent>().FlexibleSize = { 1.0f, -1.0f };
		auto& button = panel.AddComponent<ButtonComponent>();
		button.Navigation = NavigationMode::Explicit;
		button.SelectOnDown = canvas.GetUUID();
		button.PressedColor = { 0.5f, 0.25f, 0.125f, 1.0f };
		auto& toggle = panel.AddComponent<ToggleComponent>();
		toggle.IsOn = false;
		toggle.Graphic = canvas.GetUUID();
		auto& slider = panel.AddComponent<SliderComponent>();
		slider.Value = 3.0f;
		slider.MaxValue = 10.0f;
		slider.WholeNumbers = true;
		slider.Direction = SliderDirection::TopToBottom;
		auto& scroll = panel.AddComponent<ScrollRectComponent>();
		scroll.Content = canvas.GetUUID();
		scroll.Horizontal = false;
		canvasComponent.FirstSelected = panel.GetUUID();
		auto& label = panel.AddComponent<TextRendererComponent>();
		label.Text = "Panel";
		label.VerticalAlignment = TextVerticalAlignment::Middle;
		label.Wrap = false;

		PrefabInstanceComponent& instance = child.AddComponent<PrefabInstanceComponent>();
		instance.Prefab = UUID(88);
		instance.SourceEntity = UUID(99);

		Entity character = scene->CreateEntity("Character");
		AnimatorComponent& animator = character.AddComponent<AnimatorComponent>();
		animator.Controller = UUID(4242);
		animator.Speed = 1.5f;
		animator.RootMotion = AnimatorRootMotion::Apply;
		animator.UpdateMode = AnimatorUpdateMode::UnscaledTime;
		NetworkIdentityComponent& identity = character.AddComponent<NetworkIdentityComponent>();
		identity.DestroyWithOwner = false;
		identity.ReplicateActive = false;
		NetworkTransformComponent& networkTransform = character.AddComponent<NetworkTransformComponent>();
		networkTransform.SyncScale = true;
		networkTransform.Interpolate = false;
		Entity hips = scene->CreateEntity("Hips", character);
		Entity body = scene->CreateEntity("Body", character);
		SkinnedMeshRendererComponent& skinned = body.AddComponent<SkinnedMeshRendererComponent>();
		skinned.Mesh = UUID(4300);
		skinned.Skeleton = UUID(4301);
		skinned.Materials = { UUID(5000) };
		skinned.Bones = { hips.GetUUID(), UUID(0) };
		skinned.ReceiveShadows = false;

		Entity effect = scene->CreateEntity("Effect");
		ParticleSystemComponent& particles = effect.AddComponent<ParticleSystemComponent>();
		particles.Duration = 2.5f;
		particles.Looping = false;
		particles.StartLifetime = glm::vec2(0.5f, 1.25f);
		particles.StartColor = glm::vec4(1.0f, 0.5f, 0.25f, 1.0f);
		particles.RandomStartColor = true;
		particles.SimulationSpace = ParticleSimulationSpace::World;
		particles.MaxParticles = 250;
		particles.Seed = 77;
		particles.StopAction = ParticleStopAction::Destroy;
		particles.Bursts = { { 0.25f, 40, 2, 0.5f, 0.75f } };
		particles.Shape = ParticleShape::Box;
		particles.ShapeBoxSize = glm::vec3(1.0f, 2.0f, 3.0f);
		particles.ColorOverLifetimeEnabled = true;
		particles.ColorOverLifetime = { { 0.0f, glm::vec4(1.0f) }, { 0.5f, glm::vec4(1.0f, 0.25f, 0.0f, 0.5f) }, { 1.0f, glm::vec4(0.0f) } };
		particles.SizeOverLifetime = { { 0.0f, 0.5f }, { 1.0f, 2.0f } };
		particles.TextureSheetEnabled = true;
		particles.TextureSheetTimeMode = ParticleTimeMode::FPS;
		particles.RenderMode = ParticleRenderMode::StretchedBillboard;
		particles.BlendMode = ParticleBlendMode::Additive;
		particles.Texture = UUID(6100);

		// A LOD group whose levels reference two child renderers (and one entity outside the scene).
		Entity tree = scene->CreateEntity("Tree");
		Entity treeNear = scene->CreateEntity("Tree_LOD0", tree);
		treeNear.AddComponent<MeshRendererComponent>().Mesh = UUID(4400);
		Entity treeFar = scene->CreateEntity("Tree_LOD1", tree);
		treeFar.AddComponent<MeshRendererComponent>().Mesh = UUID(4401);
		LODGroupComponent& lod = tree.AddComponent<LODGroupComponent>();
		lod.Levels = { { 0.6f, { treeNear.GetUUID() } }, { 0.05f, { treeFar.GetUUID(), UUID(77) } } };
		lod.LocalReferencePoint = glm::vec3(0.0f, 1.5f, 0.0f);
		lod.Size = 3.25f;
		lod.ForceLOD = 1;
		return scene;
	}

}

TEST_SUITE("Serialization")
{
	TEST_CASE("SceneSerializer: every component round-trips and re-saving is byte-identical")
	{
		Ref<Scene> scene = BuildFullScene();
		const std::string first = SceneSerializer::Serialize(*scene);

		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Warnings = &warnings;
		Result<Ref<Scene>> loaded = SceneSerializer::Deserialize(first, options);
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsOk() ? "" : loaded.GetError()));
		CHECK(warnings.empty());
		CHECK(SceneSerializer::Serialize(**loaded) == first);

		Ref<Scene> scene2 = *loaded;
		Entity crate = scene2->FindEntityByName("Crate");
		REQUIRE(crate);
		CHECK(crate.GetComponent<RigidbodyComponent>().Mass == 12.5f);
		CHECK(crate.GetComponent<RigidbodyComponent>().FreezeRotation == glm::bvec3(true, false, true));
		CHECK(crate.GetComponent<MeshRendererComponent>().Materials == std::vector<AssetHandle>{ UUID(5000), UUID(0) });
		Entity body = scene2->FindEntityByName("Body");
		REQUIRE(body);
		CHECK(body.GetComponent<SkinnedMeshRendererComponent>().Bones == std::vector<UUID>{ scene2->FindEntityByName("Hips").GetUUID(), UUID(0) });
		CHECK(scene2->FindEntityByName("Character").GetComponent<AnimatorComponent>().RootMotion == AnimatorRootMotion::Apply);
		const ParticleSystemComponent& particles = scene2->FindEntityByName("Effect").GetComponent<ParticleSystemComponent>();
		CHECK(particles.Bursts == std::vector<ParticleBurst>{ { 0.25f, 40, 2, 0.5f, 0.75f } });
		CHECK(particles.ColorOverLifetime.GetKeys().size() == 3);
		CHECK(particles.SizeOverLifetime.Evaluate(1.0f) == 2.0f);
		CHECK(particles.StopAction == ParticleStopAction::Destroy);
		CHECK(particles.Texture == UUID(6100));
		const NetworkIdentityComponent& loadedIdentity = scene2->FindEntityByName("Character").GetComponent<NetworkIdentityComponent>();
		CHECK_FALSE(loadedIdentity.DestroyWithOwner);
		CHECK_FALSE(loadedIdentity.ReplicateActive);
		const Entity loadedCrate = scene2->FindEntityByName("Crate");
		CHECK(loadedCrate.GetComponent<NavMeshSurfaceComponent>().UseGeometry == NavMeshGeometry::RenderMeshes);
		CHECK(loadedCrate.GetComponent<NavMeshSurfaceComponent>().IncludeLayers == 5);
		CHECK(loadedCrate.GetComponent<NavMeshAgentComponent>().Speed == 6.0f);
		CHECK_FALSE(loadedCrate.GetComponent<NavMeshAgentComponent>().UpdatePosition);
		CHECK(std::isinf(loadedCrate.GetComponent<NavMeshAgentComponent>().RemainingDistance));
		CHECK(scene2->FindEntityByName("Character").GetComponent<NetworkTransformComponent>().SyncScale);
		Entity handle = scene2->FindEntityByName("Handle");
		REQUIRE(handle);
		CHECK(handle.GetParent() == crate);
		CHECK(handle.GetComponent<TextRendererComponent>().Text == "Hello: \"world\"\nline 2");
		const Value& properties = crate.GetComponent<ScriptComponent>().Scripts[0].Properties;
		Result<UUID> target = Reflection::FieldTraits<UUID>::FromValue(*properties.Find("target"));
		REQUIRE(target.IsOk());
		CHECK(*target == handle.GetUUID());
		CHECK(properties.Find("name")->GetString() == "42");
		CHECK(scene2->FindEntityByName("Main Camera").GetComponent<CameraComponent>().Projection == ProjectionType::Orthographic);

		// Every user-facing component appears in the test scene.
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (!info->IsSerialized())
				continue;
			const bool present = info->Name == "ID" || first.find(info->Name + ":") != std::string::npos;
			CHECK_MESSAGE(present, "missing component " << info->Name);
		}
	}

	TEST_CASE("SceneSerializer: files are human-readable YAML")
	{
		Scene scene("Readable");
		Entity entity = scene.CreateEntityWithUUID(UUID(1234), "Lamp");
		entity.AddComponent<LightComponent>().Type = LightType::Spot;
		entity.GetTransform().SetRotationEuler({ 90, 0, 0 });
		const std::string text = SceneSerializer::Serialize(scene);
		CHECK(text.find("FileVersion: 2") != std::string::npos);
		CHECK(text.find("Scene: Readable") != std::string::npos);
		CHECK(text.find("Entity: 1234") != std::string::npos);
		CHECK(text.find("Type: Spot") != std::string::npos);
		CHECK(text.find("Rotation: [90, 0, 0]") != std::string::npos);
		CHECK(text.find("WorldTransform") == std::string::npos);
	}

	TEST_CASE("SceneSerializer: hand-written files with paths and partial components load")
	{
		const char* yaml = R"(FileVersion: 1
Scene: Authored
Entities:
  - Entity: 10
    EntityInfo: { Name: Floor }
    Transform: { Translation: [0, -1, 0], Rotation: [0, 45, 0], Scale: [20, 1, 20] }
    MeshRenderer: { Mesh: Builtin/Cube, Materials: [Assets/Materials/Wood.mat] }
    BoxCollider: {}
  - Entity: 11
    EntityInfo: { Name: Lamp }
    Relationship: { Parent: 10 }
    Light: { Type: Point, Color: [1, 0.5, 0], Range: 25 }
)";
		PathResolver resolver;
		SceneLoadOptions options;
		options.Resolver = &resolver;
		Result<Ref<Scene>> scene = SceneSerializer::Deserialize(yaml, options);
		REQUIRE_MESSAGE(scene.IsOk(), (scene.IsOk() ? "" : scene.GetError()));
		Entity floor = (*scene)->FindEntityByName("Floor");
		REQUIRE(floor);
		CHECK(floor.GetComponent<MeshRendererComponent>().Mesh == UUID(1));
		CHECK(floor.GetComponent<MeshRendererComponent>().Materials == std::vector<AssetHandle>{ UUID(5000) });
		CHECK(floor.GetComponent<BoxColliderComponent>().Size == glm::vec3(1.0f));
		CHECK(floor.GetTransform().GetRotationEuler() == glm::vec3(0, 45, 0));
		Entity lamp = (*scene)->FindEntityByName("Lamp");
		CHECK(lamp.GetParent() == floor); // the missing Children list was rebuilt from Parent
		CHECK(lamp.GetComponent<LightComponent>().Type == LightType::Point);
		CHECK(lamp.GetComponent<LightComponent>().Range == 25.0f);
	}

	TEST_CASE("SceneSerializer: unknown data warns, malformed data fails")
	{
		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Warnings = &warnings;

		Result<Ref<Scene>> tolerant = SceneSerializer::Deserialize(R"(FileVersion: 1
Scene: S
Entities:
  - Entity: 1
    EntityInfo: { Name: A, Mood: happy }
    Teleporter: { Range: 5 }
    Relationship: { Parent: 999 }
)",
			options);
		REQUIRE(tolerant.IsOk());
		CHECK(warnings.size() == 3); // unknown field, unknown component, missing parent
		CHECK((*tolerant)->GetRootEntities().size() == 1);

		CHECK(SceneSerializer::Deserialize("Scene: [unclosed").IsError());
		CHECK(SceneSerializer::Deserialize("Hello: world").IsError());
		CHECK(SceneSerializer::Deserialize("FileVersion: 99\nScene: Future\n").IsError());
		Result<Ref<Scene>> badField = SceneSerializer::Deserialize("FileVersion: 1\nScene: S\nEntities:\n  - Entity: 1\n    Light: { Intensity: bright }\n");
		REQUIRE(badField.IsError());
		CHECK(badField.GetError().find("Light.Intensity") != std::string::npos);
		CHECK(SceneSerializer::Deserialize("FileVersion: 1\nScene: S\nEntities:\n  - Entity: 1\n  - Entity: 1\n").IsError());
		CHECK(SceneSerializer::Deserialize("FileVersion: 1\nScene: S\nEntities:\n  - Entity: 0\n").IsError());
	}

	TEST_CASE("SceneSerializer: hierarchy cycles in files are broken, not followed")
	{
		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Warnings = &warnings;
		Result<Ref<Scene>> scene = SceneSerializer::Deserialize(R"(FileVersion: 1
Scene: Cycle
Entities:
  - Entity: 1
    Relationship: { Parent: 2, Children: [2] }
  - Entity: 2
    Relationship: { Parent: 1, Children: [1] }
)",
			options);
		REQUIRE(scene.IsOk());
		CHECK_FALSE(warnings.empty());
		CHECK((*scene)->GetEntitiesInHierarchyOrder().size() == 2);
	}

	TEST_CASE("SceneSerializer: files on disk")
	{
		Tests::TemporaryDirectory directory;
		Ref<Scene> scene = BuildFullScene();
		const std::filesystem::path path = directory / "Level.scene";
		REQUIRE(SceneSerializer::SaveToFile(*scene, path).IsOk());
		Result<Ref<Scene>> loaded = SceneSerializer::LoadFromFile(path);
		REQUIRE(loaded.IsOk());
		CHECK((*loaded)->GetEntityCount() == scene->GetEntityCount());
		Result<Ref<Scene>> missing = SceneSerializer::LoadFromFile(directory / "Missing.scene");
		CHECK(missing.IsError());
	}

	TEST_CASE("SceneSerializer: prefab files")
	{
		Ref<Scene> scene = BuildFullScene();
		Ref<Prefab> prefab = Prefab::CreateFromEntity(scene->FindEntityByName("Crate"));
		REQUIRE(prefab);
		const std::string text = SceneSerializer::SerializePrefab(*prefab);
		CHECK(text.find("Prefab: Crate") != std::string::npos);

		Result<Ref<Prefab>> loaded = SceneSerializer::DeserializePrefab(text);
		REQUIRE(loaded.IsOk());
		CHECK((*loaded)->GetRootEntity().GetName() == "Crate");
		CHECK(SceneSerializer::SerializePrefab(**loaded) == text);

		CHECK(SceneSerializer::DeserializePrefab("FileVersion: 1\nPrefab: Two\nEntities:\n  - Entity: 1\n  - Entity: 2\n").IsError());
		CHECK(SceneSerializer::DeserializePrefab(SceneSerializer::Serialize(*scene)).IsError());
	}

	TEST_CASE("SceneSerializer: files end with their entity count, so a file cut short is an error that names it")
	{
		Ref<Scene> scene = BuildFullScene();
		const std::string text = SceneSerializer::Serialize(*scene);
		const std::string countLine = fmt::format("EntityCount: {}\n", scene->GetEntityCount());
		REQUIRE(text.size() > countLine.size());
		CHECK(text.substr(text.size() - countLine.size()) == countLine);

		// Cut at any line end before the last one, the scene no longer loads (it used to load the entities
		// that were left, as a smaller scene).
		size_t cuts = 0;
		for (size_t end = text.find('\n'); end != std::string::npos && end + 1 < text.size(); end = text.find('\n', end + 1))
		{
			INFO("cut after line " << cuts + 1);
			CHECK(SceneSerializer::Deserialize(text.substr(0, end + 1)).IsError());
			cuts++;
		}
		CHECK(cuts > 20);
		Result<Ref<Scene>> lastEntityLost = SceneSerializer::Deserialize(text.substr(0, text.rfind("  - Entity:")));
		REQUIRE(lastEntityLost.IsError());
		CHECK(lastEntityLost.GetError().find("no EntityCount") != std::string::npos);

		// A count that disagrees with the entities (cut inside the number, or edited by hand) or is no count.
		std::string wrongCount = text.substr(0, text.size() - countLine.size()) + fmt::format("EntityCount: {}\n", scene->GetEntityCount() + 1);
		Result<Ref<Scene>> wrong = SceneSerializer::Deserialize(wrongCount);
		REQUIRE(wrong.IsError());
		CHECK(wrong.GetError().find(fmt::format("lists {} entities", scene->GetEntityCount())) != std::string::npos);
		CHECK(SceneSerializer::Deserialize("FileVersion: 2\nScene: S\nEntities: []\nEntityCount: -1\n").IsError());
		CHECK(SceneSerializer::Deserialize("FileVersion: 2\nScene: S\nEntities: []\nEntityCount: many\n").IsError());
		CHECK(SceneSerializer::Deserialize("FileVersion: 2\nScene: S\nEntities: []\nEntityCount: [1]\n").IsError());
		CHECK(SceneSerializer::Deserialize("FileVersion: 2\nScene: S\nEntities: []\nEntityCount: 0\n").IsOk());
		CHECK(SceneSerializer::Deserialize("FileVersion: 2\nScene: S\nEntityCount: 0\n").IsOk());
		// A version 1 file that has a count is checked as well.
		CHECK(SceneSerializer::Deserialize("FileVersion: 1\nScene: S\nEntities:\n  - Entity: 1\nEntityCount: 2\n").IsError());

		// From a file, the error names it.
		Tests::TemporaryDirectory directory;
		const std::filesystem::path path = directory / "Level.scene";
		REQUIRE(FileSystem::WriteTextAtomic(path, text.substr(0, text.rfind("  - Entity:"))).IsOk());
		Result<Ref<Scene>> truncated = SceneSerializer::LoadFromFile(path);
		REQUIRE(truncated.IsError());
		CHECK(truncated.GetError().find(FileSystem::ToUTF8(path)) != std::string::npos);

		// Prefabs end with their count too.
		Ref<Prefab> prefab = Prefab::CreateFromEntity(scene->FindEntityByName("Crate"));
		REQUIRE(prefab);
		const std::string prefabText = SceneSerializer::SerializePrefab(*prefab);
		CHECK(prefabText.find("FileVersion: 2") != std::string::npos);
		CHECK(prefabText.find(fmt::format("EntityCount: {}\n", prefab->GetScene()->GetEntityCount())) != std::string::npos);
		const std::filesystem::path prefabPath = directory / "Crate.prefab";
		REQUIRE(FileSystem::WriteTextAtomic(prefabPath, prefabText.substr(0, prefabText.rfind("  - Entity:"))).IsOk());
		Result<Ref<Prefab>> truncatedPrefab = SceneSerializer::LoadPrefabFromFile(prefabPath);
		REQUIRE(truncatedPrefab.IsError());
		CHECK(truncatedPrefab.GetError().find(FileSystem::ToUTF8(prefabPath)) != std::string::npos);
		CHECK(truncatedPrefab.GetError().find("no EntityCount") != std::string::npos);
	}

	TEST_CASE("SceneSerializer: FileVersion 1 files without an entity count still load, with one note per file")
	{
		Tests::TemporaryDirectory directory;
		const std::filesystem::path scenePath = directory / "Old.scene";
		const std::filesystem::path prefabPath = directory / "Old.prefab";
		REQUIRE(FileSystem::WriteTextAtomic(scenePath, "FileVersion: 1\nScene: Old\nEntities:\n  - Entity: 1\n    EntityInfo: { Name: A }\n  - Entity: 2\n").IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(prefabPath, "FileVersion: 1\nPrefab: Old\nEntities:\n  - Entity: 1\n    EntityInfo: { Name: Root }\n").IsOk());
		const Tests::LogCapture log;
		auto notesAbout = [&log](const std::filesystem::path& file) {
			size_t notes = 0;
			for (const LogEntry& entry : log.GetEntries(LogLevel::Info))
			{
				if (entry.Message.find(FileSystem::ToUTF8(file)) != std::string::npos && entry.Message.find("no EntityCount") != std::string::npos)
					notes++;
			}
			return notes;
		};

		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Warnings = &warnings;
		for (int i = 0; i < 2; i++)
		{
			Result<Ref<Scene>> scene = SceneSerializer::LoadFromFile(scenePath, options);
			REQUIRE(scene.IsOk());
			CHECK((*scene)->GetEntityCount() == 2);
			REQUIRE(SceneSerializer::LoadPrefabFromFile(prefabPath, options).IsOk());
		}
		CHECK(warnings.empty());
		CHECK(notesAbout(scenePath) == 1);
		CHECK(notesAbout(prefabPath) == 1);

		// Saving writes the current version, with its count: no note for the saved file.
		Result<Ref<Scene>> old = SceneSerializer::LoadFromFile(scenePath);
		REQUIRE(old.IsOk());
		const std::filesystem::path savedPath = directory / "Saved.scene";
		REQUIRE(SceneSerializer::SaveToFile(**old, savedPath).IsOk());
		REQUIRE(SceneSerializer::LoadFromFile(savedPath).IsOk());
		CHECK(notesAbout(savedPath) == 0);
	}

	TEST_CASE("SceneSerializer: JSON views and patches for remote control")
	{
		Scene scene;
		Entity entity = scene.CreateEntity("Lamp");
		entity.AddComponent<LightComponent>();
		const ComponentInfo& light = *ComponentRegistry::Find("Light");

		nlohmann::json json = SceneSerializer::EntityToJson(entity);
		CHECK(json["name"] == "Lamp");
		CHECK(json["id"].is_string());
		CHECK(json["components"]["Light"]["Type"] == "Directional");

		REQUIRE(SceneSerializer::ApplyComponentJson(entity, light, nlohmann::json::parse(R"({"Intensity": 4, "Color": [1, 0, 0], "Type": "Spot"})")).IsOk());
		CHECK(entity.GetComponent<LightComponent>().Intensity == 4.0f);
		CHECK(entity.GetComponent<LightComponent>().Type == LightType::Spot);

		// A bad field rejects the whole patch.
		Result<void> bad = SceneSerializer::ApplyComponentJson(entity, light, nlohmann::json::parse(R"({"Intensity": 9, "Color": "red"})"));
		CHECK(bad.IsError());
		CHECK(entity.GetComponent<LightComponent>().Intensity == 4.0f);
		CHECK(SceneSerializer::ApplyComponentJson(entity, light, nlohmann::json::parse(R"({"Nope": 1})")).IsError());
		CHECK(SceneSerializer::ApplyComponentJson(entity, *ComponentRegistry::Find("Rigidbody"), nlohmann::json::object()).IsError());
		CHECK(SceneSerializer::ApplyComponentJson(entity, *ComponentRegistry::Find("ID"), nlohmann::json::parse(R"({"ID": "5"})")).IsError());
	}
}

TEST_SUITE("Project")
{
	TEST_CASE("Project: settings round-trip")
	{
		ProjectSettings settings;
		settings.Name = "Tetris";
		settings.StartScene = "Assets/Scenes/Main.scene";
		settings.Player.Width = 800;
		settings.Player.Fullscreen = true;
		settings.Player.HeadlessFrameRate = 30;
		settings.Network.Port = 27015;
		settings.Network.BindAddress = "127.0.0.1";
		settings.Network.MaxClients = 8;
		settings.Network.TickRate = 30;
		settings.Network.SendRate = 15;
		settings.Network.InterpolationDelay = 0.15f;
		settings.Network.Timeout = 20;
		settings.Network.MaxMessageSize = 4096;
		settings.Network.MaxMessagesPerSecond = 60;
		settings.Physics.Gravity = { 0, -20, 0 };
		settings.Physics.FixedTimestep = 0.02f;
		settings.Physics.LayerNames[8] = "Blocks";
		settings.Physics.SetLayersCollide(8, 5, false);
		settings.Version = "2.4.1 beta";
		settings.Scripting.MemoryLimitMB = 64;
		settings.Scripting.InstructionBudget = 0;
		settings.Scripting.DefinitionBudget = 123'456;
		settings.Tags.push_back("Block");
		settings.Rendering.Instancing = false;
		settings.Rendering.LODBias = 0.75f;
		settings.Rendering.MaximumLODLevel = 2;
		settings.Assets.TextureCompression = TextureCompressionQuality::High;
		settings.Assets.MaxTextureSize = 2048;

		const std::string text = ProjectSerializer::Serialize(settings);
		std::vector<std::string> warnings;
		Result<ProjectSettings> loaded = ProjectSerializer::Deserialize(text, &warnings);
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsOk() ? "" : loaded.GetError()));
		CHECK(warnings.empty());
		CHECK(loaded->Name == "Tetris");
		CHECK(loaded->StartScene == std::filesystem::path("Assets/Scenes/Main.scene"));
		CHECK(loaded->Player.Width == 800);
		CHECK(loaded->Player.Fullscreen);
		CHECK(loaded->Player.HeadlessFrameRate == 30);
		CHECK(loaded->Network.Port == 27015);
		CHECK(loaded->Network.BindAddress == "127.0.0.1");
		CHECK(loaded->Network.MaxClients == 8);
		CHECK(loaded->Network.TickRate == 30);
		CHECK(loaded->Network.SendRate == 15);
		CHECK(loaded->Network.InterpolationDelay == doctest::Approx(0.15f));
		CHECK(loaded->Network.Timeout == 20);
		CHECK(loaded->Network.MaxMessageSize == 4096);
		CHECK(loaded->Network.MaxMessagesPerSecond == 60);
		CHECK(loaded->Physics.Gravity == glm::vec3(0, -20, 0));
		CHECK(loaded->Physics.FixedTimestep == doctest::Approx(0.02f));
		CHECK(loaded->Physics.FindLayer("Blocks") == 8u);
		CHECK_FALSE(loaded->Physics.LayersCollide(5, 8));
		CHECK(loaded->Physics.LayersCollide(5, 5));
		CHECK(loaded->Version == "2.4.1 beta");
		CHECK(loaded->Scripting.MemoryLimitMB == 64);
		CHECK(loaded->Scripting.InstructionBudget == 0);
		CHECK(loaded->Scripting.DefinitionBudget == 123'456);
		CHECK(std::find(loaded->Tags.begin(), loaded->Tags.end(), "Block") != loaded->Tags.end());
		CHECK_FALSE(loaded->Rendering.Instancing);
		CHECK(loaded->Rendering.LODBias == 0.75f);
		CHECK(loaded->Rendering.MaximumLODLevel == 2);
		CHECK(loaded->Assets.TextureCompression == TextureCompressionQuality::High);
		CHECK(loaded->Assets.MaxTextureSize == 2048);
		CHECK(ProjectSerializer::Serialize(*loaded) == text);
	}

	TEST_CASE("Project: files without a version or scripting section get the defaults")
	{
		Result<ProjectSettings> loaded = ProjectSerializer::Deserialize("FileVersion: 1\nProject: { Name: Old }\n");
		REQUIRE(loaded.IsOk());
		const ScriptingSettings defaults;
		CHECK(loaded->Version == "1.0");
		CHECK(loaded->Assets == ImportDefaults()); // textures stay as they were
		CHECK(ProjectSerializer::Deserialize("FileVersion: 1\nProject: { Name: Bad }\nAssets: { TextureCompression: Best }\n").IsError());
		CHECK(ProjectSerializer::Deserialize("FileVersion: 1\nProject: { Name: Bad }\nAssets: { MaxTextureSize: 1000 }\n").IsError());
		CHECK(loaded->Player.HeadlessFrameRate == 60);
		CHECK(loaded->Network.Port == 7777);
		CHECK(loaded->Network.BindAddress == "127.0.0.1");
		CHECK(loaded->Network.SendRate == 30);
		CHECK(loaded->Scripting.MemoryLimitMB == defaults.MemoryLimitMB);
		CHECK(loaded->Scripting.InstructionBudget == defaults.InstructionBudget);
		CHECK(loaded->Scripting.DefinitionBudget == defaults.DefinitionBudget);
		CHECK(loaded->Rendering.Instancing);
		CHECK(loaded->Rendering.LODBias == 1.0f);
		CHECK(loaded->Rendering.MaximumLODLevel == 0);

		// A version that YAML reads as a number stays the text written.
		Result<ProjectSettings> numeric = ProjectSerializer::Deserialize("Project: { Name: x, Version: 1.10 }");
		REQUIRE(numeric.IsOk());
		CHECK(numeric->Version == "1.10");
	}

	TEST_CASE("Project: invalid files are rejected with a reason")
	{
		CHECK(ProjectSerializer::Deserialize("Name: x").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nPhysics: { FixedTimestep: 0 }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nPlayer: { Width: wide }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nPlayer: { HeadlessFrameRate: 1001 }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nPlayer: { HeadlessFrameRate: -1 }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nPlayer: { HeadlessFrameRate: 1000 }").IsOk());
		for (const char* network : { "{ Port: 70000 }", "{ BindAddress: localhost }", "{ BindAddress: 1.2.3 }", "{ BindAddress: 1.2.3.256 }", "{ BindAddress: 01.2.3.4 }",
				 "{ MaxClients: 0 }", "{ MaxClients: 1025 }", "{ TickRate: 0 }", "{ TickRate: 241 }", "{ SendRate: 61 }", "{ InterpolationDelay: -0.1 }",
				 "{ InterpolationDelay: 2 }", "{ Timeout: 0 }", "{ MaxMessageSize: 100 }", "{ MaxMessagesPerSecond: 0 }", "{ Port: many }" })
		{
			INFO(network);
			CHECK(ProjectSerializer::Deserialize(fmt::format("Project: {{ Name: x }}\nNetwork: {}", network)).IsError());
		}
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nNetwork: { Port: 0, BindAddress: 192.168.0.10, TickRate: 240, SendRate: 240 }").IsOk());
		for (const char* rendering : { "{ LODBias: 0 }", "{ LODBias: 101 }", "{ LODBias: .nan }", "{ LODBias: many }", "{ MaximumLODLevel: 8 }", "{ MaximumLODLevel: -1 }", "{ Instancing: maybe }" })
		{
			INFO(rendering);
			CHECK(ProjectSerializer::Deserialize(fmt::format("Project: {{ Name: x }}\nRendering: {}", rendering)).IsError());
		}
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nRendering: { Instancing: false, LODBias: 100, MaximumLODLevel: 7 }").IsOk());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x, AssetDirectory: /abs }").IsError());
		CHECK(ProjectSerializer::Deserialize("FileVersion: 7\nProject: { Name: x }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x, Version: '' }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x, Version: \"1.0\\n2\" }").IsError());
		CHECK(ProjectSerializer::Deserialize(fmt::format("Project: {{ Name: x, Version: {} }}", std::string(ProjectSettings::MaxVersionLength + 1, '9'))).IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x, Version: [1, 0] }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nScripting: { MemoryLimitMB: -1 }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nScripting: { MemoryLimitMB: 2000000 }").IsError());
		CHECK(ProjectSerializer::Deserialize("Project: { Name: x }\nScripting: { InstructionBudget: lots }").IsError());
	}

	TEST_CASE("Project: create, load and the active project")
	{
		Tests::TemporaryDirectory directory;
		Result<Ref<Project>> created = Project::Create(directory.GetPath(), "MyGame");
		REQUIRE_MESSAGE(created.IsOk(), (created.IsOk() ? "" : created.GetError()));
		CHECK(std::filesystem::is_directory((*created)->GetAssetDirectory()));
		CHECK(std::filesystem::is_directory((*created)->GetLibraryDirectory()));
		CHECK(Project::Create(directory.GetPath(), "MyGame").IsError());
		CHECK(Project::Create(directory.GetPath(), "Bad/Name").IsError());

		Result<Ref<Project>> loaded = Project::Load(directory.GetPath());
		REQUIRE(loaded.IsOk());
		CHECK((*loaded)->GetSettings().Name == "MyGame");
		CHECK(Project::Load((*created)->GetProjectFile()).IsOk());

		Project::SetActive(*loaded);
		CHECK(Project::GetActive() == *loaded);
		Project::SetActive(nullptr);
		CHECK_FALSE(Project::GetActive());
	}
}
