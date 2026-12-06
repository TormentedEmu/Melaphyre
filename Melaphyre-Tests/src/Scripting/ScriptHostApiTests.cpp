#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/Math/Projection.h"
#include "Melaphyre/Physics/PhysicsSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scripting/AssetScriptProvider.h"
#include "Melaphyre/Scripting/CameraProjection.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>

// The parts of the Lua API that talk to the host and to other modules, tested from C++ where Lua
// alone cannot observe them: camera math, host services, Scene.Load and Assets with a real project,
// the scene's field-change notification, unscaled time, and missing subsystems.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	class ScopedActiveAssetManager
	{
	public:
		explicit ScopedActiveAssetManager(Ref<AssetManagerBase> manager) { AssetManager::SetActive(std::move(manager)); }
		~ScopedActiveAssetManager() { AssetManager::SetActive(nullptr); }

		ScopedActiveAssetManager(const ScopedActiveAssetManager&) = delete;
		ScopedActiveAssetManager& operator=(const ScopedActiveAssetManager&) = delete;
	};

	// Restores the project-less engine state however the test ends.
	struct ScopedActiveProject
	{
		ScopedActiveProject() = default;
		~ScopedActiveProject()
		{
			Project::SetActive(nullptr);
			static_cast<void>(Engine::OpenProjectAssets());
		}

		ScopedActiveProject(const ScopedActiveProject&) = delete;
		ScopedActiveProject& operator=(const ScopedActiveProject&) = delete;
	};

	// Counts ISceneSystem::OnComponentChanged calls while registered.
	struct ChangeLog
	{
		std::vector<std::string> Changes; // "<entity>.<component>"
	};

	ChangeLog& GetChangeLog()
	{
		static ChangeLog s_Log;
		return s_Log;
	}

	class ChangeRecorder final : public ISceneSystem
	{
	public:
		void OnComponentChanged(Entity entity, const ComponentInfo& component) override
		{
			GetChangeLog().Changes.push_back(entity.GetName() + "." + component.Name);
		}
	};

	Scope<ISceneSystem> CreateChangeRecorder([[maybe_unused]] Scene& scene)
	{
		return CreateScope<ChangeRecorder>();
	}

	class ScopedChangeRecorder
	{
	public:
		ScopedChangeRecorder()
		{
			GetChangeLog().Changes.clear();
			SceneSystemDescriptor descriptor;
			descriptor.Name = "ChangeRecorder";
			descriptor.Create = &CreateChangeRecorder;
			SceneSystemRegistry::Register(std::move(descriptor));
		}

		~ScopedChangeRecorder() { SceneSystemRegistry::Unregister("ChangeRecorder"); }

		ScopedChangeRecorder(const ScopedChangeRecorder&) = delete;
		ScopedChangeRecorder& operator=(const ScopedChangeRecorder&) = delete;
	};

	// Scenes started inside run without physics.
	class ScopedNoPhysics
	{
	public:
		ScopedNoPhysics() { PhysicsSystem::UnregisterSceneSystem(); }
		~ScopedNoPhysics() { PhysicsSystem::RegisterSceneSystem(); }

		ScopedNoPhysics(const ScopedNoPhysics&) = delete;
		ScopedNoPhysics& operator=(const ScopedNoPhysics&) = delete;
	};

	glm::mat4 CameraWorld(const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale = glm::vec3(1.0f))
	{
		return glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
	}

	void CheckNear(const glm::vec3& actual, const glm::vec3& expected, float epsilon)
	{
		INFO("actual (" << actual.x << ", " << actual.y << ", " << actual.z << "), expected (" << expected.x << ", " << expected.y << ", " << expected.z << ")");
		CHECK(glm::length(actual - expected) <= epsilon);
	}

	bool Contains(const std::string& text, std::string_view fragment)
	{
		return text.find(fragment) != std::string::npos;
	}

}

TEST_SUITE("Scripting")
{
	TEST_CASE("CameraProjection: matches the engine's reversed-Z projection matrices")
	{
		CameraComponent camera;
		camera.FieldOfView = 70.0f;
		camera.NearClip = 0.3f;
		camera.FarClip = 500.0f;
		const glm::vec2 screen(1280.0f, 720.0f);
		const glm::mat4 world = CameraWorld(glm::vec3(3.0f, 2.0f, -1.0f), glm::quat(glm::radians(glm::vec3(-15.0f, 40.0f, 5.0f))));
		std::optional<CameraProjection> projection = CameraProjection::Create(camera, world, screen);
		REQUIRE(projection);
		CHECK_FALSE(projection->IsOrthographic());

		// The same pixel as the engine's matrix gives (Projection::PerspectiveReversedZ).
		const glm::mat4 matrix = Projection::PerspectiveReversedZ(glm::radians(70.0f), screen.x / screen.y, 0.3f, 500.0f);
		const glm::vec3 point(5.0f, 4.0f, -8.0f);
		const glm::vec4 clip = matrix * glm::inverse(world) * glm::vec4(point, 1.0f);
		const glm::vec2 device = glm::vec2(clip) / clip.w;
		const glm::vec3 screenPoint = projection->WorldToScreenPoint(point);
		CHECK(screenPoint.x == doctest::Approx((device.x + 1.0f) * 0.5f * screen.x).epsilon(1e-4));
		CHECK(screenPoint.y == doctest::Approx((1.0f - device.y) * 0.5f * screen.y).epsilon(1e-4));
		CHECK(screenPoint.z == doctest::Approx(clip.w).epsilon(1e-5));

		// Rays start on the near plane: reversed-Z depth 1.
		const WorldRay ray = projection->ScreenToWorldRay(glm::vec2(100.0f, 650.0f));
		const glm::vec4 originClip = matrix * glm::inverse(world) * glm::vec4(ray.Origin, 1.0f);
		CHECK(originClip.z / originClip.w == doctest::Approx(1.0f).epsilon(1e-4));
		CHECK(glm::length(ray.Direction) == doctest::Approx(1.0f));
		const glm::vec3 along = projection->WorldToScreenPoint(ray.Origin + ray.Direction * 40.0f);
		CHECK(along.x == doctest::Approx(100.0f).epsilon(1e-4));
		CHECK(along.y == doctest::Approx(650.0f).epsilon(1e-4));

		// Round trips at several depths.
		for (const glm::vec3& sample : { glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(640.0f, 360.0f, 10.0f), glm::vec3(1280.0f, 720.0f, 250.0f), glm::vec3(17.0f, 700.0f, 0.5f) })
			CheckNear(projection->WorldToScreenPoint(projection->ScreenToWorldPoint(sample)), sample, 2e-2f);
	}

	TEST_CASE("CameraProjection: orthographic cameras, scaled cameras and points on the camera plane")
	{
		CameraComponent camera;
		camera.Projection = ProjectionType::Orthographic;
		camera.OrthographicSize = 4.0f;
		const glm::vec2 screen(400.0f, 200.0f);
		std::optional<CameraProjection> projection = CameraProjection::Create(camera, CameraWorld(glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(3.0f, 0.5f, 2.0f)), screen);
		REQUIRE(projection);
		CHECK(projection->IsOrthographic());
		// Scale is ignored: the view is 8 units high and 16 wide (2:1).
		CheckNear(projection->ScreenToWorldPoint(glm::vec3(400.0f, 0.0f, 5.0f)), glm::vec3(8.0f, 4.0f, -5.0f), 1e-4f);
		const WorldRay ray = projection->ScreenToWorldRay(glm::vec2(0.0f, 200.0f));
		CheckNear(ray.Direction, glm::vec3(0.0f, 0.0f, -1.0f), 1e-6f);
		CheckNear(ray.Origin, glm::vec3(-8.0f, -4.0f, -camera.NearClip), 1e-4f);

		// A perspective camera and a point exactly on its plane: finite, far outside the view.
		camera.Projection = ProjectionType::Perspective;
		projection = CameraProjection::Create(camera, glm::mat4(1.0f), screen);
		REQUIRE(projection);
		const glm::vec3 onPlane = projection->WorldToScreenPoint(glm::vec3(1.0f, 0.0f, 0.0f));
		CHECK(std::isfinite(onPlane.x));
		CHECK(std::isfinite(onPlane.y));
		CHECK(onPlane.z == 0.0f);
		CHECK(onPlane.x > 1e6f);
	}

	TEST_CASE("CameraProjection: no projection without a screen area or a usable camera rotation")
	{
		CameraComponent camera;
		CHECK_FALSE(CameraProjection::Create(camera, glm::mat4(1.0f), glm::vec2(0.0f, 600.0f)));
		CHECK_FALSE(CameraProjection::Create(camera, glm::mat4(1.0f), glm::vec2(800.0f, 0.0f)));
		CHECK_FALSE(CameraProjection::Create(camera, glm::mat4(1.0f), glm::vec2(-1.0f, 600.0f)));
		CHECK_FALSE(CameraProjection::Create(camera, glm::mat4(1.0f), glm::vec2(std::numeric_limits<float>::quiet_NaN(), 600.0f)));
		CHECK_FALSE(CameraProjection::Create(camera, glm::scale(glm::mat4(1.0f), glm::vec3(0.0f)), glm::vec2(800.0f, 600.0f)));
		glm::mat4 broken(1.0f);
		broken[3][0] = std::numeric_limits<float>::infinity();
		CHECK_FALSE(CameraProjection::Create(camera, broken, glm::vec2(800.0f, 600.0f)));

		// Invalid camera values are repaired, not turned into NaN.
		camera.FieldOfView = 0.0f;
		camera.NearClip = -1.0f;
		camera.FarClip = std::numeric_limits<float>::quiet_NaN();
		std::optional<CameraProjection> repaired = CameraProjection::Create(camera, glm::mat4(1.0f), glm::vec2(800.0f, 600.0f));
		REQUIRE(repaired);
		const WorldRay ray = repaired->ScreenToWorldRay(glm::vec2(10.0f, 10.0f));
		CHECK(std::isfinite(ray.Origin.x + ray.Origin.y + ray.Origin.z));
		CHECK(std::isfinite(ray.Direction.x + ray.Direction.y + ray.Direction.z));
	}

	TEST_CASE("Scripting: Camera functions give nil without a camera or a screen, and the default screen is the project's")
	{
		ScriptingFixture fixture;
		fixture.Start();
		ScriptEngine::SetScreenSize(std::nullopt);
		// No active project in the tests: 1280 x 720.
		CHECK(fixture.Run("return Screen.width .. 'x' .. Screen.height") == "1280x720");
		CHECK(fixture.Run("return Camera.main") == "nil");
		CHECK(fixture.Run("return Camera.ScreenToWorldRay(Vec2(1, 2))") == "nil");

		Entity camera = fixture.GetScene().CreateEntity("Camera");
		camera.AddComponent<CameraComponent>();
		CHECK(fixture.Run("return Camera.main.name") == "Camera");
		ScriptEngine::SetScreenSize(ScriptScreenSize{ 0, 0 });
		CHECK(fixture.Run("return Camera.WorldToScreenPoint(Vec3(0, 0, -1))") == "nil");
		ScriptEngine::SetScreenSize(ScriptScreenSize{ 640, 480 });
		CHECK(fixture.Run("local p = Camera.WorldToScreenPoint(Vec3(0, 0, -1)) return p.x .. ',' .. p.y") == "320.0,240.0");
		// Inactive cameras are not the main camera.
		camera.GetComponent<EntityInfoComponent>().Active = false;
		CHECK(fixture.Run("return Camera.main") == "nil");
	}

	TEST_CASE("Scripting: cursor requests reach the host handler once per change")
	{
		ScriptingFixture fixture;
		fixture.Start();
		std::vector<CursorState> requests;
		auto record = [&requests](const CursorState& state) { requests.push_back(state); };
		ScriptEngine::SetCursorHandler(record);
		fixture.Run("Screen.cursorLockMode = 'Locked' Screen.cursorVisible = false Screen.cursorVisible = false");
		REQUIRE(requests.size() == 2);
		CHECK(requests[0] == CursorState{ true, CursorLockMode::Locked });
		CHECK(requests[1] == CursorState{ false, CursorLockMode::Locked });
		CHECK(ScriptEngine::GetCursorState() == CursorState{ false, CursorLockMode::Locked });

		// Hosts reset the requests when Play stops; they survive scene switches otherwise.
		ScriptEngine::ResetHostRequests();
		REQUIRE(requests.size() == 3);
		CHECK(requests[2] == CursorState());
		ScriptEngine::SetTargetFrameRate(30);
		ScriptEngine::ResetHostRequests();
		CHECK(ScriptEngine::GetTargetFrameRate() == UncappedFrameRate);
		CHECK(requests.size() == 3);

		// Without a handler (headless runs) requests are only recorded.
		ScriptEngine::SetCursorHandler({});
		fixture.Run("Screen.cursorVisible = false");
		CHECK_FALSE(ScriptEngine::GetCursorState().Visible);
	}

	TEST_CASE("Scripting: fullscreen requests reach the host handler once per change")
	{
		ScriptingFixture fixture;
		fixture.Start();
		std::vector<bool> requests;
		auto record = [&requests](bool fullscreen) { requests.push_back(fullscreen); };
		ScriptEngine::SetFullscreenHandler(record);
		CHECK(fixture.Run("return Screen.fullScreen") == "false");
		fixture.Run("Screen.fullScreen = true Screen.fullScreen = true");
		REQUIRE(requests.size() == 1);
		CHECK(requests[0]);
		CHECK(fixture.Run("return Screen.fullScreen") == "true");

		// The host reports what its window is; a request for that state changes nothing.
		ScriptEngine::SetFullscreenState(false);
		CHECK(fixture.Run("return Screen.fullScreen") == "false");
		fixture.Run("Screen.fullScreen = false");
		CHECK(requests.size() == 1);

		// When Play stops the record goes back to windowed without touching the window.
		ScriptEngine::RequestFullscreen(true);
		REQUIRE(requests.size() == 2);
		ScriptEngine::ResetHostRequests();
		CHECK_FALSE(ScriptEngine::IsFullscreen());
		CHECK(requests.size() == 2);

		// Without a handler (the editor, headless runs) requests are only recorded.
		ScriptEngine::SetFullscreenHandler({});
		fixture.Run("Screen.fullScreen = true");
		CHECK(ScriptEngine::IsFullscreen());
		ScriptEngine::ResetHostRequests();
	}

	TEST_CASE("Scripting: Scene.Load without a host explains what is missing")
	{
		ScriptingFixture fixture;
		fixture.Start();
		ScriptEngine::SetSceneLoadHandler({});
		const std::string error = fixture.RunExpectingError("Scene.Load('Assets/Scenes/Level2.scene')");
		CHECK(Contains(error, "Scene.Load: no scene host is installed"));
		CHECK(ScriptEngine::RequestSceneLoad(SceneLoadRequest{}).IsError());
	}

	TEST_CASE("Scripting: Scene.Load finds project scenes by path, name and id")
	{
		TestProject project;
		project.WriteText("Assets/Scenes/Level1.scene", "FileVersion: 1\n");
		project.WriteText("Assets/Scenes/Level2.scene", "FileVersion: 1\n");
		project.WriteText("Assets/Extra/Level2.scene", "FileVersion: 1\n");
		project.WriteText("Assets/Materials/Red.mat", MaterialSerializer::Serialize(MaterialProperties()));
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		ScopedActiveAssetManager active(manager);

		ScriptingFixture fixture;
		fixture.Start();
		std::vector<SceneLoadRequest> requests;
		auto record = [&requests](const SceneLoadRequest& request) -> Result<void> {
			requests.push_back(request);
			return {};
		};
		ScriptEngine::SetSceneLoadHandler(record);

		fixture.Run("Scene.Load('Assets/Scenes/Level1.scene')");
		fixture.Run("Scene.Load('Level1')");
		const AssetHandle level1 = *manager->ResolveReference("Assets/Scenes/Level1.scene");
		fixture.Run(fmt::format("Scene.Load('{}')", static_cast<uint64_t>(level1)));
		fixture.Run("Scene.Load(Assets.Find('Assets/Scenes/Level2.scene'))");
		REQUIRE(requests.size() == 4);
		for (size_t i = 0; i < 3; i++)
		{
			CHECK(requests[i].Scene == level1);
			CHECK(requests[i].Path == "Assets/Scenes/Level1.scene");
		}
		CHECK(requests[3].Path == "Assets/Scenes/Level2.scene");

		CHECK(Contains(fixture.RunExpectingError("Scene.Load('Level2')"), "'Level2' names several scenes ('Assets/Extra/Level2.scene', 'Assets/Scenes/Level2.scene'); use the path"));
		CHECK(Contains(fixture.RunExpectingError("Scene.Load('Assets/Materials/Red.mat')"), "expects a Scene (got a Material)"));
		CHECK(Contains(fixture.RunExpectingError("Scene.Load('Level3')"), "there is no scene 'Level3'"));
		CHECK(requests.size() == 4);
	}

	TEST_CASE("Scripting: project materials are read-only, copies are owned by the playing scene")
	{
		TestProject project;
		MaterialProperties red;
		red.BaseColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
		project.WriteText("Assets/Materials/Red.mat", MaterialSerializer::Serialize(red));
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		ScopedActiveAssetManager active(manager);
		const AssetHandle handle = *manager->ResolveReference("Assets/Materials/Red.mat");
		const std::string fileBefore = project.ReadText("Assets/Materials/Red.mat");

		AssetHandle instance = 0;
		AssetHandle created = 0;
		{
			ScriptingFixture fixture;
			Entity cube = fixture.GetScene().CreateEntity("Cube");
			cube.AddComponent<MeshRendererComponent>().Materials = { handle };
			fixture.Start();

			CHECK(fixture.Run("local m = Assets.Load('Assets/Materials/Red.mat') return m.isReadOnly, m.path, m.baseColor.r") == "true");
			CHECK(fixture.Run("return Assets.Load('Assets/Materials/Red.mat').path") == "Assets/Materials/Red.mat");
			const std::string error = fixture.RunExpectingError("Assets.Load('Assets/Materials/Red.mat').metallic = 1");
			CHECK(Contains(error, "Material.metallic: 'Red' is a project material and read-only from scripts"));
			CHECK(manager->GetAsset<Material>(handle)->GetProperties() == red);

			const uint64_t version = manager->GetAssetVersion(handle);
			CHECK(fixture.Run("local r = Scene.FindEntityByName('Cube'):GetComponent('MeshRenderer') local i = r:GetMaterialInstance() i.metallic = 1 return i.id") != "");
			const MeshRendererComponent& renderer = cube.GetComponent<MeshRendererComponent>();
			REQUIRE(renderer.Materials.size() == 1);
			instance = renderer.Materials[0];
			CHECK(IsMemoryAssetHandle(instance));
			REQUIRE(manager->GetAsset<Material>(instance));
			CHECK(manager->GetAsset<Material>(instance)->GetProperties().Metallic == 1.0f);
			CHECK(manager->GetAsset<Material>(instance)->GetProperties().BaseColor == red.BaseColor);
			CHECK(manager->GetAssetVersion(handle) == version); // the project material is untouched

			created = std::stoull(fixture.Run("return Assets.CreateMaterial({ name = 'Blue' }).id"));
			CHECK(manager->IsAssetHandleValid(created));
			CHECK(fixture.GetSystem().GetMaterials().GetCount() == 2);
		}
		// Play stopped: the scene's materials are gone; the project's file never changed.
		CHECK_FALSE(manager->IsAssetHandleValid(instance));
		CHECK_FALSE(manager->IsAssetHandleValid(created));
		CHECK(manager->IsAssetHandleValid(handle));
		CHECK(project.ReadText("Assets/Materials/Red.mat") == fileBefore);
	}

	TEST_CASE("Scripting: removing materials is not a script change (regression)")
	{
		// Every Play removes the materials its scripts made; each removal used to count as a script
		// change and rebuilt the editor's script definitions.
		TestProject project;
		project.WriteText("Assets/Scripts/Spin.lua", "return {}\n");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		ScopedActiveAssetManager active(manager);

		AssetScriptProvider provider;
		std::vector<AssetHandle> changed;
		auto record = [&changed](AssetHandle script) { changed.push_back(script); };
		provider.AddChangeListener(record);

		const AssetHandle material = manager->AddMemoryAsset(CreateRef<Material>());
		provider.OnAssetEvent(AssetEvent::Reloaded, material);
		REQUIRE(manager->RemoveMemoryAsset(material));
		provider.OnAssetEvent(AssetEvent::Removed, material);
		CHECK(changed.empty());

		// Scripts it served still report removals, after their type is gone.
		const AssetHandle script = *provider.FindScript("Assets/Scripts/Spin.lua");
		REQUIRE(provider.LoadScript(script));
		provider.OnAssetEvent(AssetEvent::Removed, script);
		CHECK(changed == std::vector<AssetHandle>{ script });
	}

	TEST_CASE("Scripting: unknown asset references and wrong types give nil or a clear error")
	{
		ScriptingFixture fixture;
		fixture.Start();
		CHECK(fixture.Run("return Assets.Load('Assets/Missing.mat')") == "nil");
		CHECK(fixture.Run("return Assets.Find('Assets/../Outside.mat')") == "nil");
		CHECK(fixture.Run("return Assets.Find('Builtin/Cube', 'Material')") == "nil");
		CHECK(fixture.Run("return Assets.Load('99999')") == "nil");
		CHECK(Contains(fixture.RunExpectingError("Assets.Load({})"), "Assets.Load expects an asset path, an id or an Asset (got table)"));
		CHECK(Contains(fixture.RunExpectingError("Assets.CreateMaterial({ baseColorMap = 'Builtin/Cube' })"), "baseColorMap expects a Texture2D (got a StaticMesh)"));
	}

	TEST_CASE("Scripting: field writes from Lua notify the running systems")
	{
		ScopedChangeRecorder recorder;
		ScriptingFixture fixture;
		Entity lamp = fixture.GetScene().CreateEntity("Lamp");
		lamp.AddComponent<LightComponent>();
		fixture.Start();

		fixture.Run("Scene.FindEntityByName('Lamp'):GetComponent('Light').intensity = 4");
		CHECK(lamp.GetComponent<LightComponent>().Intensity == 4.0f);
		CHECK(GetChangeLog().Changes == std::vector<std::string>{ "Lamp.Light" });

		// A failed write changes and notifies nothing.
		fixture.RunExpectingError("Scene.FindEntityByName('Lamp'):GetComponent('Light').intensity = 'bright'");
		CHECK(GetChangeLog().Changes.size() == 1);

		// Material slots changed by MeshRenderer methods notify too.
		fixture.Run("local e = Scene.FindEntityByName('Lamp') e:AddComponent('MeshRenderer'):GetMaterialInstance()");
		CHECK(GetChangeLog().Changes.back() == "Lamp.MeshRenderer");

		// The scene path itself, outside Lua.
		const ComponentInfo* light = ComponentRegistry::Find(entt::type_hash<LightComponent>::value());
		REQUIRE(light);
		const FieldInfo* range = light->FindField("Range");
		REQUIRE(range);
		REQUIRE(fixture.GetScene().SetComponentField(lamp, *light, *range, Value::Float(25.0)).IsOk());
		CHECK(lamp.GetComponent<LightComponent>().Range == 25.0f);
		CHECK(GetChangeLog().Changes.size() == 3);
		Entity bare = fixture.GetScene().CreateEntity("Bare");
		CHECK(fixture.GetScene().SetComponentField(bare, *light, *range, Value::Float(1.0)).IsError());
		CHECK(fixture.GetScene().SetComponentField(Entity(), *light, *range, Value::Float(1.0)).IsError());
		CHECK(GetChangeLog().Changes.size() == 3);
	}

	TEST_CASE("Scripting: entity name, tag, layer and active writes notify the running systems (regression)")
	{
		ScopedChangeRecorder recorder;
		ScriptingFixture fixture;
		fixture.GetScene().CreateEntity("Lamp");
		fixture.Start();

		fixture.Run("local e = Scene.FindEntityByName('Lamp') e.layer = 3 e.tag = 'Player' e.active = false e.active = true e.name = 'Lantern'");
		const std::vector<std::string> expected = { "Lamp.EntityInfo", "Lamp.EntityInfo", "Lamp.EntityInfo", "Lamp.EntityInfo", "Lantern.EntityInfo" };
		CHECK(GetChangeLog().Changes == expected);
		// Setting the active state it already has changes nothing.
		fixture.Run("Scene.FindEntityByName('Lantern').active = true");
		CHECK(GetChangeLog().Changes.size() == expected.size());
	}

	TEST_CASE("Scripting: the active project sets Application.version and the Lua limits")
	{
		TemporaryDirectory directory("MelaphyreProjectScripting");
		Result<Ref<Project>> project = Project::Create(directory.GetPath(), "Versioned");
		REQUIRE(project.IsOk());
		(*project)->GetSettings().Version = "3.1.4-rc1";
		(*project)->GetSettings().Scripting.MemoryLimitMB = 96;
		(*project)->GetSettings().Scripting.InstructionBudget = 7'000'000;
		(*project)->GetSettings().Scripting.DefinitionBudget = 0;

		ScriptingFixture fixture;
		const ScriptSettings before = ScriptEngine::GetSettings();
		ScopedActiveProject restore;
		Project::SetActive(*project);
		REQUIRE(Engine::OpenProjectAssets().IsOk());
		const ScriptSettings applied = ScriptEngine::GetSettings();
		CHECK(applied.MemoryLimit == 96ull * 1024 * 1024);
		CHECK(applied.InstructionBudget == 7'000'000);
		CHECK(applied.DefinitionBudget == 0);
		// The host's choices stay.
		CHECK(applied.RandomSeed == before.RandomSeed);
		CHECK(applied.RecordApiCoverage == before.RecordApiCoverage);

		fixture.Start();
		CHECK(fixture.Run("return Application.version") == "3.1.4-rc1");

		Project::SetActive(nullptr);
		REQUIRE(Engine::OpenProjectAssets().IsOk());
		CHECK(fixture.Run("return Application.version") == std::string(DefaultProjectVersion));
	}

	TEST_CASE("Scene: unscaled time keeps running while the time scale is 0")
	{
		Scene scene("Clock");
		scene.OnRuntimeStart();
		scene.SetTimeScale(0.0f);
		for (int i = 0; i < 4; i++)
			scene.OnUpdateRuntime(0.25f);
		CHECK(scene.GetTime() == 0.0);
		CHECK(scene.GetUnscaledTime() == doctest::Approx(1.0));
		CHECK(scene.GetLastUnscaledDeltaTime() == doctest::Approx(0.25f));
		CHECK(scene.GetLastDeltaTime() == 0.0f);

		// A stepped frame of a paused scene counts one fixed step in both clocks.
		scene.SetPaused(true);
		scene.OnUpdateRuntime(0.25f);
		CHECK(scene.GetUnscaledTime() == doctest::Approx(1.0));
		scene.Step(1);
		scene.OnUpdateRuntime(0.25f);
		CHECK(scene.GetUnscaledTime() == doctest::Approx(1.0 + scene.GetFixedTimestep()));
		CHECK(scene.GetTime() == doctest::Approx(scene.GetFixedTimestep()));

		// Every Play starts from 0.
		scene.OnRuntimeStop();
		scene.OnRuntimeStart();
		CHECK(scene.GetUnscaledTime() == 0.0);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scripting: Physics members explain that the scene has no physics")
	{
		ScopedNoPhysics noPhysics;
		ScriptingFixture fixture;
		fixture.Start();
		CHECK(Contains(fixture.RunExpectingError("Physics.Raycast(Vec3(0, 0, 0), Vec3(0, 0, -1))"), "Physics.Raycast: the scene has no physics"));
		CHECK(Contains(fixture.RunExpectingError("return Physics.gravity"), "Physics.gravity: the scene has no physics"));
		// Pure geometry needs no physics.
		CHECK(fixture.Run("return Physics.RaycastPlane(Vec3(0, 1, 0), Vec3(0, -1, 0)).y") == "0.0");
	}

	TEST_CASE("Scripting: rays parallel to a plane or a collider face miss")
	{
		ScriptingFixture fixture;
		Entity floor = fixture.GetScene().CreateEntity("Floor");
		floor.AddComponent<BoxColliderComponent>().Size = glm::vec3(10.0f, 1.0f, 10.0f);
		fixture.Start();
		fixture.Step(1);
		// Along the plane, in it, and barely tilted away from it.
		CHECK(fixture.Run("return Physics.RaycastPlane(Vec3(0, 0, 0), Vec3(1, 0, 0))") == "nil");
		CHECK(fixture.Run("return Physics.RaycastPlane(Vec3(0, 1, 0), Vec3(1, 1e-9, 0))") == "nil");
		CHECK(fixture.Run("return Physics.RaycastPlane(Vec3(0, 1, 0), Vec3(1, -1e-3, 0)) ~= nil") == "true");
		// A ray skimming above the box's top face (y = 0.5) never touches it.
		CHECK(fixture.Run("return Physics.Raycast(Vec3(-20, 0.51, 0), Vec3(1, 0, 0))") == "nil");
		CHECK(fixture.Run("return Physics.Raycast(Vec3(-20, 0.49, 0), Vec3(1, 0, 0)).entity.name") == "Floor");
	}
}
