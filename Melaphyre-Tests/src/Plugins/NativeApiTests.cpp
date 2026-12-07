#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/NativeApi.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <thread>

// The engine's half of the interop called directly, as a plugin would through Melaphyre.ScriptCore:
// every function must survive malformed input (Docs/Design/CSharpPlugins.md §4). No runtime is needed.

namespace Melaphyre::Tests {

	namespace {

		using namespace Interop;

		InteropString Text(std::string_view text)
		{
			return ToInteropString(text);
		}

		// Sets the edit scene (the plugins' context scene outside play mode) for one test.
		class ScopedContextScene
		{
		public:
			ScopedContextScene()
				: m_Scene(CreateRef<Scene>("NativeApi"))
			{
				PluginManager::SetEditScene(m_Scene);
			}

			~ScopedContextScene() { PluginManager::SetEditScene(nullptr); }

			ScopedContextScene(const ScopedContextScene&) = delete;
			ScopedContextScene& operator=(const ScopedContextScene&) = delete;

			Scene& Get() { return *m_Scene; }
		private:
			Ref<Scene> m_Scene;
		};

		uint64_t Create(std::string_view name, uint64_t parent = 0)
		{
			std::string error;
			const uint64_t id = GetNativeApi().CreateEntity(Text(name), parent, &error, &AppendToString);
			INFO("CreateEntity: " << error);
			REQUIRE(id != 0);
			return id;
		}

	}

	TEST_SUITE("Plugins")
	{
		TEST_CASE("Plugins: the managed API table is refused when an entry is missing, OnEngineEvent included (regression)")
		{
			ManagedApi api;
			api.Version = InteropVersion;
			api.Size = sizeof(ManagedApi);
			api.LoadPlugin = [](int32_t, InteropString, InteropString, void*, WriteStringFn) -> int32_t { return 0; };
			api.UnloadPlugin = [](int32_t) -> int32_t { return 0; };
			api.UnloadAllPlugins = []() -> int32_t { return 0; };
			api.OnSceneStart = []() {};
			api.OnSceneStop = []() {};
			api.OnUpdate = [](float) {};
			api.OnFixedUpdate = [](float) {};
			api.InvokeHandler = [](int32_t, InteropString, void*, WriteStringFn) -> int32_t { return 0; };
			api.OnNetworkEvent = [](int32_t, uint32_t, InteropString, InteropString, uint64_t) {};
			api.OnEngineEvent = [](InteropString, InteropString) {};
			CHECK(DotNetHost::IsValidManagedApi(api));
			api.OnEngineEvent = nullptr;
			CHECK_FALSE(DotNetHost::IsValidManagedApi(api));
			api.OnEngineEvent = [](InteropString, InteropString) {};
			api.Version = InteropVersion + 1;
			CHECK_FALSE(DotNetHost::IsValidManagedApi(api));
		}

		TEST_CASE("Plugins: native API functions without a context scene report it")
		{
			const NativeApi& api = GetNativeApi();
			REQUIRE(PluginManager::GetContextScene() == nullptr);
			CHECK(api.Version == InteropVersion);
			CHECK(api.Size == sizeof(NativeApi));

			std::string error;
			CHECK(api.CreateEntity(Text("Orphan"), 0, &error, &AppendToString) == 0);
			CHECK(error.find("no scene is active") != std::string::npos);
			CHECK(api.FindEntityByName(Text("Orphan")) == 0);
			CHECK(api.IsEntityValid(1234) == StatusFailed);
			CHECK(api.DestroyEntity(1234) == StatusNoScene);
			float xyz[3] = {};
			CHECK(api.GetPosition(1234, xyz) == StatusNoScene);
			double time = -1.0;
			float deltaTime = -1.0f;
			float fixedDeltaTime = -1.0f;
			api.GetTime(&time, &deltaTime, &fixedDeltaTime);
			CHECK(time == 0.0);
			CHECK(deltaTime == 0.0f);
			CHECK(fixedDeltaTime == 0.0f);
			api.GetTime(nullptr, nullptr, nullptr);
			const float origin[3] = { 0.0f, 0.0f, 0.0f };
			const float down[3] = { 0.0f, -1.0f, 0.0f };
			uint64_t hit = 0;
			float values[7] = {};
			CHECK(api.Raycast(origin, down, 10.0f, ~0u, &hit, values) == StatusNoScene);
			CHECK(api.Raycast(nullptr, down, 10.0f, ~0u, &hit, values) == StatusInvalidArgument);
		}

		TEST_CASE("Plugins: native API entity and transform functions validate their input")
		{
			ScopedContextScene scene;
			const NativeApi& api = GetNativeApi();
			std::string error;

			// Malformed strings and missing parents.
			CHECK(api.CreateEntity(InteropString{ nullptr, 5 }, 0, &error, &AppendToString) == 0);
			CHECK(error.find("not a valid string") != std::string::npos);
			CHECK(api.CreateEntity(InteropString{ "x", -1 }, 0, nullptr, nullptr) == 0);
			error.clear();
			CHECK(api.CreateEntity(Text("Child"), 987654321, &error, &AppendToString) == 0);
			CHECK(error.find("parent entity 987654321 does not exist") != std::string::npos);

			const uint64_t parent = Create("Parent");
			const uint64_t child = Create("Child", parent);
			const uint64_t unnamed = Create("");
			CHECK(api.IsEntityValid(child) == StatusOk);
			CHECK(api.FindEntityByName(Text("Child")) == child);
			CHECK(api.FindEntityByName(InteropString{ nullptr, 3 }) == 0);
			std::string name;
			CHECK(api.GetEntityName(unnamed, &name, &AppendToString) == StatusOk);
			CHECK(name == "Entity");
			CHECK(api.GetEntityName(42, &name, &AppendToString) == StatusInvalidEntity);
			CHECK(api.GetEntityName(0, nullptr, nullptr) == StatusInvalidEntity);

			// World-space transforms under a rotated, scaled parent.
			Entity parentEntity = scene.Get().GetEntityByUUID(parent);
			parentEntity.GetTransform().Translation = glm::vec3(10.0f, 0.0f, 0.0f);
			parentEntity.GetTransform().SetRotation(glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
			parentEntity.GetTransform().Scale = glm::vec3(2.0f);
			const float position[3] = { 1.0f, 2.0f, 3.0f };
			REQUIRE(api.SetPosition(child, position) == StatusOk);
			float read[4] = {};
			REQUIRE(api.GetPosition(child, read) == StatusOk);
			CHECK(read[0] == doctest::Approx(1.0f).epsilon(1e-4));
			CHECK(read[1] == doctest::Approx(2.0f).epsilon(1e-4));
			CHECK(read[2] == doctest::Approx(3.0f).epsilon(1e-4));
			const glm::quat rotation = glm::normalize(glm::quat(0.9f, 0.1f, 0.3f, -0.2f));
			const float xyzw[4] = { rotation.x, rotation.y, rotation.z, rotation.w };
			REQUIRE(api.SetRotation(child, xyzw) == StatusOk);
			REQUIRE(api.GetRotation(child, read) == StatusOk);
			CHECK(std::abs(glm::dot(glm::quat(read[3], read[0], read[1], read[2]), rotation)) == doctest::Approx(1.0f).epsilon(1e-5));

			const float nan = std::numeric_limits<float>::quiet_NaN();
			const float invalidPosition[3] = { 0.0f, nan, 0.0f };
			const float zeroRotation[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			CHECK(api.SetPosition(child, invalidPosition) == StatusInvalidArgument);
			CHECK(api.SetRotation(child, zeroRotation) == StatusInvalidArgument);
			CHECK(api.SetPosition(child, nullptr) == StatusInvalidArgument);
			CHECK(api.GetRotation(child, nullptr) == StatusInvalidArgument);
			CHECK(api.SetPosition(42, position) == StatusInvalidEntity);
			// A parent with zero scale cannot be inverted.
			parentEntity.GetTransform().Scale = glm::vec3(0.0f);
			CHECK(api.SetPosition(child, position) == StatusFailed);

			// Destroying is immediate in edit mode; the ID is invalid afterwards.
			CHECK(api.DestroyEntity(parent) == StatusOk);
			CHECK(api.IsEntityValid(child) == StatusFailed);
			CHECK(api.DestroyEntity(parent) == StatusInvalidEntity);
		}

		TEST_CASE("Plugins: native API component functions validate names, JSON and fields")
		{
			ScopedContextScene scene;
			const NativeApi& api = GetNativeApi();
			const uint64_t id = Create("Lamp");
			std::string text;

			CHECK(api.HasComponent(id, Text("Light")) == StatusFailed);
			CHECK(api.HasComponent(id, Text("NoSuchComponent")) == StatusUnknownComponent);
			CHECK(api.HasComponent(id, Text("ID")) == StatusUnknownComponent); // hidden from scripts and plugins
			CHECK(api.HasComponent(id, InteropString{ nullptr, 4 }) == StatusInvalidArgument);
			CHECK(api.AddComponent(id, Text("NoSuchComponent"), &text, &AppendToString) == StatusUnknownComponent);
			CHECK(text.find("no component named 'NoSuchComponent'") != std::string::npos);
			text.clear();
			CHECK(api.GetComponentJson(id, Text("Light"), &text, &AppendToString) == StatusFailed);
			CHECK(text.find("has no Light component") != std::string::npos);

			REQUIRE(api.AddComponent(id, Text("Light"), nullptr, nullptr) == StatusOk);
			CHECK(api.HasComponent(id, Text("Light")) == StatusOk);
			text.clear();
			REQUIRE(api.GetComponentJson(id, Text("Light"), &text, &AppendToString) == StatusOk);
			const nlohmann::json light = nlohmann::json::parse(text);
			CHECK(light["Intensity"].get<double>() == doctest::Approx(1.0));
			CHECK(light["Type"] == "Directional");

			REQUIRE(api.SetComponentFieldsJson(id, Text("Light"), Text(R"({"Intensity": 3, "Type": "Point"})"), nullptr, nullptr) == StatusOk);
			const LightComponent& component = scene.Get().GetEntityByUUID(id).GetComponent<LightComponent>();
			CHECK(component.Intensity == 3.0f);
			CHECK(component.Type == LightType::Point);

			// Invalid patches change nothing.
			for (std::string_view patch : { "{", "[1]", "42", R"({"Intensity": "bright"})", R"({"Intensity": 5, "NoSuchField": 1})", R"({"Intensity": 5, "Type": "Sideways"})" })
			{
				INFO("Patch: " << patch);
				text.clear();
				CHECK(api.SetComponentFieldsJson(id, Text("Light"), Text(patch), &text, &AppendToString) != StatusOk);
				CHECK_FALSE(text.empty());
				CHECK(component.Intensity == 3.0f);
			}
			CHECK(api.SetComponentFieldsJson(id, Text("Light"), InteropString{ nullptr, 2 }, nullptr, nullptr) == StatusInvalidArgument);

			// Required components cannot be removed.
			text.clear();
			CHECK(api.RemoveComponent(id, Text("Transform"), &text, &AppendToString) == StatusFailed);
			CHECK_FALSE(text.empty());
			CHECK(api.RemoveComponent(id, Text("Light"), nullptr, nullptr) == StatusOk);
			CHECK(api.HasComponent(id, Text("Light")) == StatusFailed);
			CHECK(api.RemoveComponent(42, Text("Light"), nullptr, nullptr) == StatusInvalidEntity);
		}

		TEST_CASE("Plugins: native API component methods convert JSON arguments by parameter type")
		{
			ScopedContextScene scene;
			const NativeApi& api = GetNativeApi();
			const uint64_t id = Create("Body");
			REQUIRE(api.AddComponent(id, Text("Rigidbody"), nullptr, nullptr) == StatusOk);
			std::string text;

			CHECK(api.InvokeComponentMethodJson(id, Text("Rigidbody"), Text("NoSuchMethod"), Text("[]"), &text, &AppendToString) == StatusFailed);
			CHECK(text.find("has no method 'NoSuchMethod'") != std::string::npos);
			text.clear();
			CHECK(api.InvokeComponentMethodJson(id, Text("Rigidbody"), Text("AddForce"), Text("{"), &text, &AppendToString) == StatusInvalidArgument);
			CHECK(text.find("must be a JSON array") != std::string::npos);
			text.clear();
			CHECK(api.InvokeComponentMethodJson(id, Text("Rigidbody"), Text("AddForce"), Text("[[1, 2, 3], \"Force\", 1, 2, 3, 4, 5]"), &text, &AppendToString) == StatusInvalidArgument);
			CHECK(text.find("argument(s), got 7") != std::string::npos);
			text.clear();
			CHECK(api.InvokeComponentMethodJson(id, Text("Rigidbody"), Text("AddForce"), Text("[\"up\"]"), &text, &AppendToString) == StatusInvalidArgument);
			CHECK(text.find("Rigidbody.AddForce argument 1") != std::string::npos);
			// Valid arguments reach the method, which reports that the scene is not simulating.
			text.clear();
			CHECK(api.InvokeComponentMethodJson(id, Text("Rigidbody"), Text("AddForce"), Text("[[0, 10, 0]]"), &text, &AppendToString) == StatusFailed);
			CHECK(text.find("Rigidbody.AddForce") != std::string::npos);
			CHECK(api.InvokeComponentMethodJson(id, Text("Rigidbody"), InteropString{ nullptr, 1 }, Text("[]"), nullptr, nullptr) == StatusInvalidArgument);
		}

		TEST_CASE("Plugins: native API input, logging and threads are safe")
		{
			const NativeApi& api = GetNativeApi();
			CHECK(api.GetKey(-1, KeyQueryDown) == StatusInvalidArgument);
			CHECK(api.GetKey(33, KeyQueryDown) == StatusInvalidArgument); // no key has code 33
			CHECK(api.GetKey(static_cast<int32_t>(KeyCode::Space), 7) == StatusInvalidArgument);

			InputState input;
			InputState* previous = Input::GetActiveState();
			Input::SetActiveState(&input);
			input.InjectKey(KeyCode::Space, true);
			input.BeginFrame();
			CHECK(api.GetKey(static_cast<int32_t>(KeyCode::Space), KeyQueryDown) == 1);
			CHECK(api.GetKey(static_cast<int32_t>(KeyCode::Space), KeyQueryPressedThisFrame) == 1);
			CHECK(api.GetKey(static_cast<int32_t>(KeyCode::Space), KeyQueryReleasedThisFrame) == 0);
			CHECK(api.GetKey(static_cast<int32_t>(KeyCode::A), KeyQueryDown) == 0);
			input.EndFrame();
			Input::SetActiveState(nullptr);
			CHECK(api.GetKey(static_cast<int32_t>(KeyCode::Space), KeyQueryDown) == 0);
			Input::SetActiveState(previous);

			ScriptLogCapture log;
			api.Log(static_cast<int32_t>(LogLevel::Warning), Text("plugin warning"));
			api.Log(99, Text("clamped level"));
			api.Log(-5, InteropString{ nullptr, 10 });
			CHECK(log.Contains({ "plugin warning" }));
			CHECK(log.Contains({ "clamped level" }));
			CHECK(log.Contains({ "<an invalid log message>" }));

			// Off the main thread only logging works; scene functions see no scene.
			ScopedContextScene scene;
			Create("Visible");
			uint64_t found = 1;
			int32_t key = 1;
			std::string error;
			std::thread worker([&]() {
				api.Log(static_cast<int32_t>(LogLevel::Info), Text("from a worker thread"));
				found = api.FindEntityByName(Text("Visible"));
				key = api.GetKey(static_cast<int32_t>(KeyCode::Space), KeyQueryDown);
				api.RegisterScriptFunction(1, Text("Worker.Function"), Text(""), 1, &error, &AppendToString);
			});
			worker.join();
			CHECK(found == 0);
			CHECK(key == 0);
			CHECK(error.find("main thread") != std::string::npos);
			CHECK(log.Contains({ "from a worker thread" }));
			CHECK(api.FindEntityByName(Text("Visible")) != 0);
		}

		TEST_CASE("Plugins: engine functions refuse numbers past the float range (regression)")
		{
			// They used to cast any finite double to float (undefined past the float range).
			ScopedContextScene scene;
			AudioMixer::Configure(AudioMixerSettings::MakeDefault());
			const NativeApi& api = GetNativeApi();
			std::string result;
			CHECK(api.InvokeEngineJson(Text("AudioMixer.SetVolume"), Text(R"(["Master", 1e300])"), &result, &AppendToString) == StatusFailed);
			CHECK(result.find("decibels is out of the float range") != std::string::npos);
			result.clear();
			CHECK(api.InvokeEngineJson(Text("AudioMixer.SetVolume"), Text(R"(["Master", -6, -1e39])"), &result, &AppendToString) == StatusFailed);
			CHECK(result.find("fadeSeconds is out of the float range") != std::string::npos);
			result.clear();
			CHECK(api.InvokeEngineJson(Text("AudioMixer.SetVolume"), Text(R"(["Master", -6])"), &result, &AppendToString) == StatusOk);
			CHECK(AudioMixer::GetTargetVolume(*AudioMixer::FindBus("Master")) == -6.0f);
			AudioMixer::Configure(AudioMixerSettings::MakeDefault());
		}

		TEST_CASE("Plugins: native API registrations need a loaded plugin")
		{
			const NativeApi& api = GetNativeApi();
			std::string error;
			CHECK(api.RegisterScriptFunction(123456, Text("Ghost.Function"), Text(""), 1, &error, &AppendToString) == StatusFailed);
			CHECK(error.find("plugin 123456 is not loaded") != std::string::npos);
			error.clear();
			CHECK(api.RegisterEditorCommand(123456, Text("ghost"), Text(""), Text(""), 1, &error, &AppendToString) == StatusFailed);
			CHECK(error.find("is not loaded") != std::string::npos);
			CHECK(api.RegisterEditorCommand(123456, InteropString{ nullptr, 1 }, Text(""), Text(""), 1, nullptr, nullptr) == StatusInvalidArgument);
			CHECK(api.UnregisterPlugin(123456) == StatusOk);
			CHECK(GetNativeApiEntryName(NativeApiEntry::Raycast) == "Raycast");
			CHECK(GetNativeApiEntryName(NativeApiEntry::Count) == "Unknown");
		}
	}

}
