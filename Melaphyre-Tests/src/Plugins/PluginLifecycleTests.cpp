#include "Debug/ProfilerTestUtils.h"
#include "Input/InputTestUtils.h"
#include "Plugins/DotNetTestEnvironment.h"
#include "Scripting/ScriptingTestUtils.h"
#include "TestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/SceneAsset.h"
#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Navigation/NavMeshBuilder.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Networking/NetworkComponents.h"
#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Plugins/NativeApi.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginRegistry.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptPrefs.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The test plugin (Melaphyre-Tests/DotNet/TestPlugin) driven through its script functions and editor
// commands: the native API, the lifecycle, exceptions, and the registry seen from C++ and from Lua.

namespace Melaphyre::Tests {

	namespace {

		PluginCallResult Call(std::string_view function, nlohmann::json arguments = nlohmann::json::array())
		{
			return PluginManager::GetRegistry().InvokeScriptFunction(function, arguments);
		}

		nlohmann::json CallValue(std::string_view function, nlohmann::json arguments = nlohmann::json::array())
		{
			PluginCallResult result = Call(function, std::move(arguments));
			INFO("Plugin function: " << function);
			REQUIRE_MESSAGE(result.Succeeded, result.ExceptionType << ": " << result.Error);
			return std::move(result.Value);
		}

		std::vector<std::string> Events()
		{
			return CallValue("TestPlugin.Events").get<std::vector<std::string>>();
		}

		// The edit scene for plugin calls outside a running scene, for one test.
		class ScopedEditScene
		{
		public:
			ScopedEditScene()
				: m_Scene(CreateRef<Scene>("PluginTest"))
			{
				PluginManager::SetEditScene(m_Scene);
			}

			~ScopedEditScene() { PluginManager::SetEditScene(nullptr); }

			ScopedEditScene(const ScopedEditScene&) = delete;
			ScopedEditScene& operator=(const ScopedEditScene&) = delete;

			Scene& Get() { return *m_Scene; }
		private:
			Ref<Scene> m_Scene;
		};

		// Light.ScaleIntensity(Factor), a component method for the test.
		Result<Value> ScaleIntensity(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			LightComponent& light = scene.GetRegistry().get<LightComponent>(entity);
			Result<double> factor = arguments[0].ToFloat();
			if (factor.IsError())
				return Error("Factor: {}", factor.GetError());
			light.Intensity *= static_cast<float>(*factor);
			return Value::Float(light.Intensity);
		}

		class ScopedScaleIntensity
		{
		public:
			ScopedScaleIntensity()
				: m_Light(const_cast<ComponentInfo*>(ComponentRegistry::Find("Light")))
			{
				REQUIRE(m_Light);
				MethodInfo method;
				method.Name = "ScaleIntensity";
				method.Description = "Multiplies the intensity.";
				method.Parameters = { { "Factor", ValueType::Float } };
				method.ReturnType = ValueType::Float;
				method.Invoke = &ScaleIntensity;
				m_Light->Methods.push_back(std::move(method));
			}

			~ScopedScaleIntensity() { m_Light->Methods.pop_back(); }

			ScopedScaleIntensity(const ScopedScaleIntensity&) = delete;
			ScopedScaleIntensity& operator=(const ScopedScaleIntensity&) = delete;
		private:
			ComponentInfo* m_Light;
		};

		void StepFrames(Scene& scene, uint32_t frames)
		{
			for (uint32_t i = 0; i < frames; i++)
				scene.OnUpdateRuntime(scene.GetFixedTimestep());
		}

		// Whether a message containing `fragment` was logged at `level` after the sequence number `after`.
		bool WasLogged(uint64_t after, LogLevel level, std::string_view fragment)
		{
			for (const LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(after))
			{
				if (entry.Level == level && entry.Message.find(fragment) != std::string::npos)
					return true;
			}
			return false;
		}

	}

	TEST_SUITE("DotNet")
	{
		TEST_CASE("DotNet: the test plugin exercises every native API function")
		{
			ScopedEditScene scene;
			ScopedScaleIntensity method;
			std::array<uint64_t, Interop::NativeApiEntryCount> before{};
			for (size_t i = 0; i < Interop::NativeApiEntryCount; i++)
				before[i] = Interop::GetNativeApiCallCount(static_cast<Interop::NativeApiEntry>(i));

			const uint64_t logStart = Log::GetBuffer()->GetLatestSequence();
			{
				ScopedTestPlugin plugin;
				const nlohmann::json report = CallValue("TestPlugin.Exercise");
				INFO("Report: " << report.dump());

				Entity root = scene.Get().FindEntityByName("Exercise.Root");
				REQUIRE(root);
				CHECK(report["root"] == std::to_string(static_cast<uint64_t>(root.GetUUID())));
				CHECK(report["found"] == report["root"]);
				CHECK(report["valid"] == true);
				CHECK(report["name"] == "Exercise.Child");
				CHECK(report["position"] == nlohmann::json::parse("[1.0, 2.0, 3.0]"));
				CHECK(report["childPosition"] == nlohmann::json::parse("[1.0, 2.0, 3.0]"));
				CHECK(report["rotation"][1].get<double>() == doctest::Approx(0.70710678).epsilon(1e-5));
				CHECK(report["rotation"][3].get<double>() == doctest::Approx(0.70710678).epsilon(1e-5));
				CHECK(report["hasLight"] == true);
				CHECK(report["intensity"].get<double>() == doctest::Approx(2.5));
				CHECK(report["range"].get<double>() == doctest::Approx(7.5));
				CHECK(report["type"] == "Spot");
				CHECK(report["color"] == nlohmann::json::parse("[1.0, 0.0, 0.0]"));
				CHECK(report["scaled"].get<double>() == doctest::Approx(5.0));
				CHECK(report["missingComponent"] == true);
				CHECK(report["badField"].get<std::string>().find("Light.Intensity") != std::string::npos);
				CHECK(report["hasLightAfterRemove"] == false);
				CHECK(report["animatorSpeed"].get<double>() == doctest::Approx(1.5));
				CHECK(report["animatorRootMotion"] == "Manual");
				CHECK(report["animatorBone"] == report["child"]);
				CHECK(report["animatorNoBone"] == true);
				CHECK(report["animatorOfChild"] == true);
				CHECK(report["animatorPlay"].get<std::string>().find("Animator.Play") != std::string::npos);
				CHECK(report["particlesRate"].get<double>() == doctest::Approx(25.0));
				CHECK(report["particlesLooping"] == false);
				CHECK(report["particlesMax"] == 300);
				CHECK(report["particlesSeed"] == 7);
				CHECK(report["particlesDuration"].get<double>() == doctest::Approx(2.0));
				CHECK(report["particlesOfChild"] == true);
				CHECK(report["particlesEmit"].get<std::string>().find("ParticleSystem.Emit") != std::string::npos);
				CHECK(report["lodSize"].get<double>() == doctest::Approx(3.0));
				CHECK(report["lodForce"] == 1);
				CHECK(report["lodLevels"] == 0);
				CHECK(report["lodCurrent"] == -1); // no levels
				CHECK(report["lodBounds"] == false); // no renderers
				CHECK(report["lodOfChild"] == true);
				CHECK(report["spaceDown"] == false);
				CHECK(report["fixedDeltaTime"].get<double>() == doctest::Approx(scene.Get().GetFixedTimestep()));
				CHECK(report["raycast"].get<std::string>().find("running scene with physics") != std::string::npos);
				CHECK(report["networkState"].get<std::string>().find("is not playing") != std::string::npos);
				CHECK(report["inputActions"].get<std::string>().find("is not playing") != std::string::npos);
				CHECK(report["childValidAfterDestroy"] == false);
				CHECK(report["destroyedName"].get<std::string>().find("does not exist") != std::string::npos);

				// The plugin's changes are in the scene.
				CHECK(glm::vec3(scene.Get().GetWorldTransform(root)[3]) == glm::vec3(1.0f, 2.0f, 3.0f));
				CHECK_FALSE(root.HasComponent<LightComponent>());
				CHECK_FALSE(scene.Get().FindEntityByName("Exercise.Child"));
				CHECK(report["profilerRefused"].get<std::string>().find("no sample is open") != std::string::npos);
				CHECK(report["profilerThrown"] == "thrown");

				// A callback that leaves a sample open (its report names the plugin; a name of its own, since the
				// warning is once per plugin and sample in the process).
				CallValue("TestPlugin.LeaveExerciseSampleOpen");
				Scene running("Exercise Callbacks");
				running.OnRuntimeStart();
				StepFrames(running, 1);
				running.OnRuntimeStop();
			}

			const std::pair<LogLevel, std::string_view> levels[] = {
				{ LogLevel::Trace, "[TestPlugin] Exercise: trace" },
				{ LogLevel::Debug, "[TestPlugin] Exercise: debug" },
				{ LogLevel::Info, "[TestPlugin] Exercise: info" },
				{ LogLevel::Warning, "[TestPlugin] Exercise: warning" },
				{ LogLevel::Error, "[TestPlugin] Exercise: error" },
				{ LogLevel::Critical, "[TestPlugin] Exercise: critical" },
			};
			for (const auto& [level, message] : levels)
			{
				INFO("Expected log message: " << message);
				CHECK(WasLogged(logStart, level, message));
			}
			for (size_t i = 0; i < Interop::NativeApiEntryCount; i++)
			{
				const Interop::NativeApiEntry entry = static_cast<Interop::NativeApiEntry>(i);
				INFO("NativeApi::" << Interop::GetNativeApiEntryName(entry) << " was not called by the test plugin");
				CHECK(Interop::GetNativeApiCallCount(entry) > before[i]);
			}
		}

		TEST_CASE("DotNet: profiler markers pair, report mismatches, and each plugin callback is timed")
		{
			ProfilerResetScope profiling;
			ScriptLogCapture log;
			ScopedTestPlugin plugin;
			const nlohmann::json report = CallValue("TestPlugin.Profile");
			INFO("Report: " << report.dump());
			CHECK(report["mismatch"].get<std::string>().find("the innermost open sample is 'TestPlugin Outer'") != std::string::npos);
			CHECK(report["notOpen"].get<std::string>().find("no sample is open") != std::string::npos);
			CHECK(report["sum"] == 5);
			CHECK(report["thrown"] == "thrown inside");
			CHECK(report["afterThrow"].get<std::string>().find("no sample is open") != std::string::npos);
			CHECK(report["thrownInside"] == "thrown with a sample open");
			CHECK(report["afterThrowInside"].get<std::string>().find("no sample is open") != std::string::npos);
			CHECK(report["badName"].get<std::string>().find("not a usable sample name") != std::string::npos);
			CHECK(report["enabledOn"] == true);
			CHECK(report["enabledAfter"] == false);
			CHECK(report["lastCpuIsNumberOrNull"] == true);
			CHECK(report["lastGpuIsNumberOrNull"] == true);
			// Sample after its action ended its own sample and threw: the sample begun before it stays open.
			CHECK(report["endedOwnThenThrew"] == "thrown after ending its sample");
			CHECK(report["beforeStillOpen"] == "");
			// Off the main thread: said so, not "not a usable name".
			for (const char* key : { "workerSample", "workerEnabled", "workerSetEnabled" })
			{
				CAPTURE(key);
				CHECK(report[key].get<std::string>().find("main thread") != std::string::npos);
			}

			// Markers and Samples allocate no managed memory, whether the profiler records or not.
			const nlohmann::json allocations = CallValue("TestPlugin.ProfilerAllocations");
			INFO("Allocations: " << allocations.dump());
			CHECK(allocations["off"] == 0);
			CHECK(allocations["on"] == 0);

			// The plugin's callbacks are scopes named after it. A callback that leaves no sample open hands its
			// plugin's name to nobody (nothing to report, nothing encoded); one that does is reported once.
			Scene scene("Profiled Plugin");
			scene.OnRuntimeStart();
			Profiler::SetEnabled(true);
			const uint64_t endsBefore = Interop::GetNativeApiCallCount(Interop::NativeApiEntry::ProfilerEndCallback);
			const uint64_t reportsBefore = Interop::GetNativeApiCallCount(Interop::NativeApiEntry::ProfilerReportUnclosed);
			for (int frame = 0; frame < 2; frame++)
			{
				ProfileFrameScope scope;
				StepFrames(scene, 1);
			}
			CHECK(Interop::GetNativeApiCallCount(Interop::NativeApiEntry::ProfilerEndCallback) > endsBefore);
			CHECK(Interop::GetNativeApiCallCount(Interop::NativeApiEntry::ProfilerReportUnclosed) == reportsBefore);
			CallValue("TestPlugin.LeaveSampleOpen");
			for (int frame = 0; frame < 3; frame++)
			{
				ProfileFrameScope scope;
				StepFrames(scene, 1);
			}
			CHECK(Interop::GetNativeApiCallCount(Interop::NativeApiEntry::ProfilerReportUnclosed) > reportsBefore);
			Profiler::SetEnabled(false);
			scene.OnRuntimeStop();
			CHECK(log.Count("was not ended before its callback returned") == 1);
			CHECK(log.Contains({ "TestPlugin Forgotten", "plugin 'TestPlugin'" }));
			const ProfileLane& lane = Profiler::GetHistory().GetFrame(2).Lanes[0];
			std::optional<uint16_t> callbackDepth;
			bool markerUnderCallback = false;
			for (const ProfileSample& sample : lane.Samples)
			{
				const ProfileScopeInfo info = Profiler::GetScopeInfo(sample.Scope);
				if (info.Name.find("TestPlugin.") == 0 && info.Name.ends_with(".OnUpdate"))
				{
					CHECK(info.Category == ProfileCategory::Plugins);
					callbackDepth = sample.Depth;
				}
				else if (callbackDepth && info.Name == "TestPlugin Forgotten")
					markerUnderCallback = sample.Depth == *callbackDepth + 1;
			}
			CHECK(callbackDepth.has_value());
			CHECK(markerUnderCallback);
		}

		TEST_CASE("DotNet: lifecycle callbacks run in order with deterministic fixed steps")
		{
			ScriptLogCapture log;
			ScopedTestPlugin plugin;
			CHECK(Events() == std::vector<std::string>{ "OnLoad" });

			Scene scene("Lifecycle");
			scene.OnRuntimeStart();
			StepFrames(scene, 3);
			// A frame of two fixed steps runs two fixed updates before the update.
			scene.OnUpdateRuntime(2.0f * scene.GetFixedTimestep());
			const nlohmann::json time = CallValue("TestPlugin.Time");
			CHECK(time["FixedDeltaTime"].get<double>() == doctest::Approx(scene.GetFixedTimestep()));
			scene.OnRuntimeStop();

			const std::vector<std::string> expected = { "OnLoad", "OnSceneStart", "OnFixedUpdate", "OnUpdate", "OnFixedUpdate", "OnUpdate", "OnFixedUpdate", "OnUpdate", "OnFixedUpdate", "OnFixedUpdate", "OnUpdate", "OnSceneStop" };
			CHECK(Events() == expected);

			// A plugin unloaded while its scene plays gets OnSceneStop first.
			Scene playing("Playing");
			playing.OnRuntimeStart();
			StepFrames(playing, 1);
			CHECK(plugin.Unload());
			playing.OnRuntimeStop();
			CHECK(log.Contains({ "[TestPlugin] OnUnload" }));
		}

		TEST_CASE("DotNet: plugins use the network and hear its events")
		{
			ScopedTestPlugin plugin;
			Ref<Scene> source = CreateRef<Scene>("Prefab Source");
			source->CreateEntity("Crate").AddComponent<NetworkIdentityComponent>();
			const AssetHandle prefab = AssetManager::AddMemoryAsset(Prefab::CreateFromEntity(source->FindEntityByName("Crate")));
			Scene scene("Networked");
			scene.OnRuntimeStart();

			const nlohmann::json host = CallValue("TestPlugin.NetworkHost");
			INFO("Host: " << host.dump());
			CHECK(host["State"] == "Host");
			CHECK(host["IsServer"] == true);
			CHECK(host["IsClient"] == true);
			CHECK(host["IsHost"] == true);
			CHECK(host["IsConnected"] == true);
			CHECK(host["LocalPeer"] == 0);
			CHECK(host["Port"].get<int>() > 0);
			CHECK(host["ReportedPort"] == host["Port"]);
			StepFrames(scene, 2);
			CHECK(CallValue("TestPlugin.NetworkEvents") == nlohmann::json::array({ "connected:0" }));

			const nlohmann::json report = CallValue("TestPlugin.NetworkTalk", nlohmann::json::array({ std::to_string(static_cast<uint64_t>(prefab)) }));
			INFO("Report: " << report.dump());
			CHECK(report["networkId"].get<uint32_t>() > 0);
			CHECK(report["owner"] == 0);
			CHECK(report["isOwner"] == true);
			CHECK(report["peers"] == nlohmann::json::array({ 0 }));
			CHECK(report["stats"]["Rtt"] == 0);
			CHECK(report["noStats"] == true);
			CHECK(report["tick"].get<uint32_t>() > 0);
			CHECK(report["kick"].get<std::string>().find("no connected peer 9") != std::string::npos);
			CHECK(report["connect"].get<std::string>().find("already running") != std::string::npos);
			StepFrames(scene, 1);
			const nlohmann::json expected = nlohmann::json::array({ "connected:0", "message:0:Ping:{\"N\":1}:scene", "message:0:All:5:scene", "message:0:Jump:[1,2]:entity", "message:0:Jumped:null:entity", "message:0:Yours:null:entity" });
			CHECK(CallValue("TestPlugin.NetworkEvents") == expected);
			scene.OnRuntimeStop();
			AssetManager::RemoveMemoryAsset(prefab);
		}

		TEST_CASE("DotNet: plugins read and rebind input actions")
		{
			ScopedInputOverrides overrides;
			ScopedTestPlugin plugin;
			InputState input;
			InputState* previous = Input::GetActiveState();
			Input::SetActiveState(&input);
			Scene scene("Actions");
			scene.OnRuntimeStart();
			auto frame = [&]() {
				input.BeginFrame();
				scene.OnUpdateRuntime(scene.GetFixedTimestep());
				input.EndFrame();
			};
			input.InjectKey(KeyCode::Space, true);
			input.InjectKey(KeyCode::D, true);
			frame();

			const nlohmann::json report = CallValue("TestPlugin.InputActions");
			INFO("Report: " << report.dump());
			CHECK(report["pressed"] == true);
			CHECK(report["pressedThisFrame"] == true);
			CHECK(report["releasedThisFrame"] == false);
			CHECK(report["value"].get<double>() == doctest::Approx(1.0));
			CHECK(report["move"] == nlohmann::json::parse("[1.0, 0.0]"));
			CHECK(report["type"] == "Vector2");
			CHECK(report["disabled"] == true);
			CHECK(report["pressedWhileDisabled"] == false);
			CHECK(report["moveSlots"] == 9);
			CHECK(report["firstSlot"]["Path"] == "Keyboard/W");
			CHECK(report["firstSlot"]["Part"] == "Up");
			CHECK(report["firstSlot"]["Composite"] == "Vector2");
			CHECK(report["overridden"] == "Keyboard/J");
			CHECK(report["restored"] == "Keyboard/Space");
			CHECK(report["reset"] == "Gamepad/A");
			CHECK(report["unknown"].get<std::string>().find("no input action 'Jmup'") != std::string::npos);
			CHECK(report["badSlot"].get<std::string>().find("no slot 9") != std::string::npos);
			CHECK(report["cancelled"] == "Cancelled");
			CHECK(report["cancelledPath"].is_null());
			CHECK(report["waiting"] == "Waiting");

			input.InjectKey(KeyCode::L, true);
			frame();
			const nlohmann::json rebind = CallValue("TestPlugin.InputRebind");
			CHECK(rebind["Status"] == "Completed");
			CHECK(rebind["Path"] == "Keyboard/L");
			CHECK(InputBindingOverrides::GetAll().empty());
			scene.OnRuntimeStop();
			Input::SetActiveState(previous);
		}

		TEST_CASE("DotNet: plugins set audio bus volumes, mutes and solos")
		{
			ScopedTestPlugin plugin;
			// The mixer is process-wide; engine calls need a playing context scene all the same.
			Scene scene("Mixer");
			scene.OnRuntimeStart();
			const nlohmann::json report = CallValue("TestPlugin.AudioMixer");
			INFO("Report: " << report.dump());
			CHECK(report["buses"] == nlohmann::json::array({ "Master", "Music", "Effects", "Voice", "UI" }));
			CHECK(report["hasMusic"] == true);
			CHECK(report["volume"].get<double>() == doctest::Approx(-6.0));
			CHECK(report["gain"].get<double>() == doctest::Approx(0.501).epsilon(0.001));
			CHECK(report["fading"].get<double>() == doctest::Approx(0.0));
			CHECK(report["muted"] == true);
			CHECK(report["voiceGain"].get<double>() == 0.0);
			CHECK(report["soloed"] == true);
			CHECK(report["musicWhileSolo"].get<double>() == 0.0);
			CHECK(report["effects"] == 0);
			CHECK(report["half"].get<double>() == doctest::Approx(0.501).epsilon(0.001));
			CHECK(report["slider"].get<double>() == doctest::Approx(-6.02).epsilon(0.001));
			CHECK(report["unknown"].get<std::string>().find("there is no audio bus 'Musik' (buses: Master, Music, Effects, Voice, UI)") != std::string::npos);
			CHECK(report["noEffect"].get<std::string>().find("bus 'Music' has 0 effect(s)") != std::string::npos);
			// The plugin put everything back.
			for (uint32_t bus = 0; bus < AudioMixer::GetBusCount(); bus++)
			{
				CHECK(AudioMixer::GetVolume(bus) == 0.0f);
				CHECK_FALSE(AudioMixer::IsMuted(bus));
				CHECK_FALSE(AudioMixer::IsSoloed(bus));
			}
			scene.OnRuntimeStop();
		}

		TEST_CASE("DotNet: plugins query the scene, its hierarchy, tags and activation")
		{
			ScopedTestPlugin plugin;
			Scene scene("Queries");
			Entity root = scene.CreateEntity("Root");
			root.GetTransform().Translation = glm::vec3(10.0f, 0.0f, 0.0f);
			Entity arm = scene.CreateEntity("Arm", root);
			arm.GetTransform().Translation = glm::vec3(0.0f, 1.0f, 0.0f);
			arm.AddComponent<LightComponent>();
			Entity hand = scene.CreateEntity("Hand", arm);
			hand.GetTransform().Translation = glm::vec3(0.0f, 0.0f, -2.0f);
			hand.AddComponent<RigidbodyComponent>().IsKinematic = true;
			Entity lamp = scene.CreateEntity("Lamp");
			lamp.AddComponent<LightComponent>();
			lamp.GetComponent<EntityInfoComponent>().Tag = "Enemy";
			scene.CreateEntity("Guard", root).GetComponent<EntityInfoComponent>().Tag = "Enemy";
			scene.OnRuntimeStart();

			const nlohmann::json report = CallValue("TestPlugin.SceneQueries");
			INFO("Report: " << report.dump());
			using Json = nlohmann::json;
			CHECK(report["scene"] == "Queries");
			CHECK(report["roots"] == Json::array({ "Root", "Lamp" }));
			CHECK(report["enemies"] == Json::array({ "Guard", "Lamp" })); // hierarchy order
			CHECK(report["lights"] == Json::array({ "Arm", "Lamp" }));
			CHECK(report["none"] == 0);
			CHECK(report["badComponent"].get<std::string>().find("there is no component named 'Nonsense'") != std::string::npos);
			CHECK(report["children"] == Json::array({ "Arm", "Guard" }));
			CHECK(report["parent"] == "Arm");
			for (const char* yes : { "rootHasNoParent", "noChild", "descendant", "noDescendant", "noneBelow", "renamed", "inactiveSkipped", "keptPlace", "detached", "turned" })
			{
				CAPTURE(yes);
				CHECK(report[yes] == true);
			}
			CHECK(report["lightBelow"] == "Arm");
			CHECK(report["lightAbove"] == "Arm");
			CHECK(report["tag"] == "Enemy");
			CHECK(report["layer"] == 7);
			CHECK(report["badLayer"].get<std::string>().find("layer must be 0 to 31") != std::string::npos);
			CHECK(report["handActive"] == true);
			CHECK(report["handActiveInHierarchy"] == false);
			CHECK(report["inactiveFound"] == "Claw");
			const auto vector = [&report](const char* key) { return glm::vec3(report[key][0].get<float>(), report[key][1].get<float>(), report[key][2].get<float>()); };
			const auto near = [](const glm::vec3& a, const glm::vec3& b) { return glm::distance(a, b) < 1e-3f; };
			// Attached without keeping its place: the local position it had as a root is the one it has now.
			CHECK(near(vector("localAfterAttach"), glm::vec3(10.0f, 1.0f, -2.0f)));
			CHECK(near(vector("worldAfterAttach"), glm::vec3(20.0f, 2.0f, -2.0f)));
			CHECK(near(vector("localPosition"), glm::vec3(1.0f, 2.0f, 3.0f)));
			CHECK(near(vector("localScale"), glm::vec3(2.0f)));
			CHECK(near(vector("forward"), glm::vec3(-1.0f, 0.0f, 0.0f)));
			CHECK_FALSE(report["cycle"].is_null());
			CHECK(report["goneTag"].get<std::string>().find("does not exist") != std::string::npos);
			CHECK(report["goneParent"].get<std::string>().find("does not exist") != std::string::npos);
			CHECK(hand.GetName() == "Claw");
			CHECK(hand.GetComponent<EntityInfoComponent>().Layer == 7);
			CHECK(arm.IsActive());
			scene.OnRuntimeStop();
		}

		TEST_CASE("DotNet: plugins instantiate prefabs, load scenes and keep preferences")
		{
			ScopedTestPlugin plugin;
			Scene scene("Spawning");
			Entity root = scene.CreateEntity("Root");
			root.GetTransform().Translation = glm::vec3(1.0f, 0.0f, 0.0f);
			Entity crate = scene.CreateEntity("Crate");
			const AssetHandle handle = AssetManager::AddMemoryAsset(Prefab::CreateFromEntity(crate));
			scene.DestroyEntity(crate);
			scene.OnRuntimeStart();

			const std::string id = std::to_string(static_cast<uint64_t>(handle));
			const nlohmann::json report = CallValue("TestPlugin.Instantiate", nlohmann::json::array({ id }));
			INFO("Report: " << report.dump());
			CHECK(report["Plain"] == "Crate");
			CHECK(report["PlainParent"].is_null());
			CHECK(report["Parent"] == "Root");
			CHECK(report["Local"] == nlohmann::json::array({ 4.0, 5.0, 6.0 }));
			CHECK(report["Forward"][2].get<double>() == doctest::Approx(1.0).epsilon(0.001));
			CHECK(report["Missing"].get<std::string>().find("Assets/Nothing.prefab") != std::string::npos);
			CHECK(report["BadParent"].get<std::string>().find("the entity 12345 does not exist") != std::string::npos);
			CHECK(scene.FindEntitiesWithTag("Untagged").size() >= 3);

			// Without a host that switches scenes, Load says so; with one, the request arrives.
			PluginCallResult refused = Call("TestPlugin.LoadScene", nlohmann::json::array({ "Level2" }));
			CHECK_FALSE(refused.Succeeded);
			CHECK(refused.Error.find("no scene host is installed") != std::string::npos);
			std::vector<SceneLoadRequest> requests;
			const auto accept = [&requests](const SceneLoadRequest& request) -> Result<void> {
				requests.push_back(request);
				return {};
			};
			ScriptEngine::SetSceneLoadHandler(accept);
			const AssetHandle level = AssetManager::AddMemoryAsset(CreateRef<SceneAsset>("Level2.scene", "Assets/Scenes/Level2.scene"));
			CHECK(Call("TestPlugin.LoadScene", nlohmann::json::array({ std::to_string(static_cast<uint64_t>(level)) })).Succeeded);
			REQUIRE(requests.size() == 1);
			CHECK(requests[0].Scene == level);
			const PluginCallResult missing = Call("TestPlugin.LoadScene", nlohmann::json::array({ "Nowhere" }));
			CHECK(missing.Error.find("there is no scene 'Nowhere'") != std::string::npos);
			const PluginCallResult wrong = Call("TestPlugin.LoadScene", nlohmann::json::array({ id }));
			CHECK(wrong.Error.find("is not a scene") != std::string::npos);
			ScriptEngine::SetSceneLoadHandler(nullptr);

			TemporaryDirectory directory("MelaphyrePluginPrefs");
			const std::filesystem::path previous = ScriptEngine::GetPrefs().GetFile();
			ScriptEngine::GetPrefs().Bind(directory / "Prefs.yaml");
			const nlohmann::json prefs = CallValue("TestPlugin.Prefs");
			INFO("Prefs: " << prefs.dump());
			CHECK(prefs["missing"] == "nobody");
			CHECK(prefs["name"] == "Ada");
			CHECK(prefs["best"] == 12.5);
			CHECK(prefs["done"] == true);
			CHECK(prefs["otherType"] == -1.0);
			CHECK(prefs["hasName"] == true);
			CHECK(prefs["deleted"] == true);
			CHECK_FALSE(prefs["longKey"].is_null());
			CHECK(ScriptEngine::GetPrefs().GetNumber("Plugin.Best") == 12.5); // Lua reads the same store
			ScriptEngine::GetPrefs().DeleteAll();
			ScriptEngine::GetPrefs().Bind(previous);

			scene.OnRuntimeStop();
			AssetManager::GetActive().RemoveMemoryAsset(handle);
			AssetManager::GetActive().RemoveMemoryAsset(level);
		}

		TEST_CASE("DotNet: plugins query the navmesh and steer NavMeshAgents")
		{
			ScopedTestPlugin plugin;
			Scene scene("Navigation");
			Entity floor = scene.CreateEntity("Floor");
			floor.GetTransform().Translation = glm::vec3(0.0f, -0.5f, 0.0f);
			floor.AddComponent<BoxColliderComponent>().Size = glm::vec3(20.0f, 1.0f, 20.0f);
			Entity wall = scene.CreateEntity("Wall");
			wall.GetTransform().Translation = glm::vec3(0.0f, 1.0f, 0.0f);
			wall.AddComponent<BoxColliderComponent>().Size = glm::vec3(1.0f, 2.0f, 10.0f);
			Entity level = scene.CreateEntity("Level");
			level.AddComponent<NavMeshSurfaceComponent>();
			Result<Ref<NavMeshData>> baked = BakeNavMesh(CollectNavMeshGeometry(level, {}), MakeNavMeshBakeSettings(level.GetComponent<NavMeshSurfaceComponent>()));
			REQUIRE(baked.IsOk());
			const AssetHandle handle = AssetManager::AddMemoryAsset(*baked);
			level.GetComponent<NavMeshSurfaceComponent>().NavMeshData = handle;
			Entity agent = scene.CreateEntity("Walker");
			agent.GetTransform().Translation = glm::vec3(-6.0f, 0.0f, 7.0f);
			agent.AddComponent<NavMeshAgentComponent>().Speed = 6.0f;
			scene.OnRuntimeStart();
			StepFrames(scene, 1);

			const nlohmann::json report = CallValue("TestPlugin.Navigation", nlohmann::json::array({ "Walker" }));
			INFO("Report: " << report.dump());
			CHECK(report["hasNavMesh"] == true);
			CHECK(report["complete"] == true);
			CHECK(report["corners"].get<int>() >= 3);
			CHECK(report["offMesh"] == true);
			CHECK(report["hit"] == true);
			CHECK(report["hitX"].get<double>() == doctest::Approx(-1.0).epsilon(0.15));
			CHECK(report["sampleY"].get<double>() == doctest::Approx(0.0).epsilon(0.2));
			CHECK(report["warped"] == true);
			CHECK(report["set"] == true);
			CHECK(report["hasPath"] == true);
			CHECK(report["destinationX"].get<double>() == doctest::Approx(4.0).epsilon(0.05));
			CHECK(report["stopped"] == true);
			CHECK(report["speed"].get<double>() == doctest::Approx(6.0));
			CHECK(report["notAgent"].get<std::string>().find("'Floor' has no NavMeshAgent") != std::string::npos);
			StepFrames(scene, 180);
			const nlohmann::json state = CallValue("TestPlugin.AgentState", nlohmann::json::array({ "Walker" }));
			CHECK(state["HasPath"] == false);
			CHECK(glm::distance(glm::vec3(scene.GetWorldTransform(agent)[3]), glm::vec3(4.0f, 0.0f, 7.0f)) < 0.2f);
			scene.OnRuntimeStop();
			AssetManager::GetActive().RemoveMemoryAsset(handle);
		}

		TEST_CASE("DotNet: plugins hear joint breaks and call joint methods through ComponentProxy")
		{
			ScopedTestPlugin plugin;
			Scene scene("Joints");
			Entity weight = scene.CreateEntity("Weight");
			weight.GetTransform().Translation = glm::vec3(0.0f, 3.0f, 0.0f);
			weight.AddComponent<BoxColliderComponent>();
			weight.AddComponent<RigidbodyComponent>().Mass = 10.0f;
			weight.AddComponent<FixedJointComponent>().BreakForce = 20.0f;
			Entity door = scene.CreateEntity("Door");
			door.AddComponent<BoxColliderComponent>();
			door.AddComponent<RigidbodyComponent>();
			door.AddComponent<HingeJointComponent>();
			scene.OnRuntimeStart();
			StepFrames(scene, 3);
			const nlohmann::json report = CallValue("TestPlugin.JointBreaks", nlohmann::json::array({ "Door" }));
			INFO("Report: " << report.dump());
			REQUIRE(report["Breaks"].size() == 1);
			CHECK(report["Breaks"][0]["Entity"] == std::to_string(static_cast<uint64_t>(weight.GetUUID())));
			CHECK(report["Breaks"][0]["Joint"] == "FixedJoint");
			CHECK(report["Breaks"][0]["ConnectedBody"].is_null());
			CHECK(report["Breaks"][0]["Force"].get<double>() > 20.0);
			CHECK(report["HingeConnected"] == true);
			scene.OnRuntimeStop();
		}

		TEST_CASE("DotNet: a plugin loaded while a scene plays joins it")
		{
			Scene scene("AlreadyPlaying");
			scene.OnRuntimeStart();
			StepFrames(scene, 1);
			ScopedTestPlugin plugin;
			StepFrames(scene, 1);
			scene.OnRuntimeStop();
			CHECK(Events() == std::vector<std::string>{ "OnLoad", "OnSceneStart", "OnFixedUpdate", "OnUpdate", "OnSceneStop" });
		}

		TEST_CASE("DotNet: plugin exceptions are contained and logged with the plugin's name")
		{
			ScriptLogCapture log;
			{
				ScopedTestPlugin plugin;
				CallValue("TestPlugin.ThrowIn", nlohmann::json::array({ "OnUpdate" }));
				Scene scene("Faulty");
				scene.OnRuntimeStart();
				StepFrames(scene, 3);
				scene.OnRuntimeStop();
				CHECK(log.Contains({ "Plugin 'TestPlugin' (TestPlugin.MainPlugin): OnUpdate threw System.InvalidOperationException: TestPlugin failed in OnUpdate on purpose", "disabled until the plugin is reloaded" }));
				// The instance is disabled after the first failure: no further scene callbacks.
				CHECK(Events() == std::vector<std::string>{ "OnLoad", "OnSceneStart", "OnFixedUpdate", "OnUpdate" });

				const PluginCallResult failed = Call("TestPlugin.Fail");
				CHECK_FALSE(failed.Succeeded);
				CHECK(failed.ExceptionType == "InvalidOperationException");
				CHECK(failed.Error == "TestPlugin.Fail was called");
				CHECK(log.Contains({ "Plugin 'TestPlugin': 'TestPlugin.Fail' threw System.InvalidOperationException: TestPlugin.Fail was called" }));

				const PluginCallResult unrepresentable = Call("TestPlugin.BadResult");
				CHECK_FALSE(unrepresentable.Succeeded);
				CHECK(unrepresentable.Error.find("cannot be converted to JSON") != std::string::npos);

				const PluginCallResult missingArgument = Call("TestPlugin.Add", nlohmann::json::array({ 1 }));
				CHECK_FALSE(missingArgument.Succeeded);
				CHECK(missingArgument.ExceptionType == "IndexOutOfRangeException");

				const nlohmann::json worker = CallValue("TestPlugin.BackgroundThread");
				CHECK(worker["Error"].get<std::string>().find("must be used on the main thread") != std::string::npos);
				CHECK(log.Contains({ "logged from a worker thread" }));

				// Everything still works.
				CHECK(CallValue("TestPlugin.Add", nlohmann::json::array({ 2, 3 })).get<double>() == doctest::Approx(5.0));
			}

			// A failing OnLoad fails the load and drops what the plugin registered.
			ScopedEditScene scene;
			scene.Get().CreateEntity("TestPlugin.FailOnLoad");
			Result<int32_t> loaded = PluginManager::LoadAssembly(DotNetTestEnvironment::GetTestPluginPath(), "TestPlugin");
			REQUIRE(loaded.IsError());
			CHECK(loaded.GetError().find("Plugin 'TestPlugin': TestPlugin.MainPlugin.OnLoad threw System.InvalidOperationException: OnLoad failed on purpose") != std::string::npos);
			CHECK_FALSE(PluginManager::GetRegistry().FindScriptFunction("TestPlugin.Doomed"));
			CHECK_FALSE(PluginManager::HasLoadedPlugins());
			CHECK(log.Count("still referenced") == 0);
		}

		TEST_CASE("DotNet: editor commands and script functions round-trip JSON")
		{
			ScopedEditScene scene;
			ScopedTestPlugin plugin;
			const PluginRegistry& registry = PluginManager::GetRegistry();

			const PluginRegistryEntry* spawn = registry.FindEditorCommand("plugin.testPlugin.spawn");
			REQUIRE(spawn);
			CHECK(spawn->LocalName == "spawn");
			CHECK(spawn->PluginName == "TestPlugin");
			CHECK(spawn->Description == "Creates an entity, optionally at a position.");
			CHECK(spawn->ParameterSchema["required"] == nlohmann::json::array({ "name" }));
			const PluginRegistryEntry* describe = registry.FindEditorCommand("plugin.testPlugin.describe");
			REQUIRE(describe);
			CHECK(describe->ParameterSchema["type"] == "object");

			const PluginCallResult spawned = registry.InvokeEditorCommand("plugin.testPlugin.spawn", nlohmann::json::parse(R"({"name": "Spawned", "position": [1, 2, 3]})"));
			REQUIRE_MESSAGE(spawned.Succeeded, spawned.Error);
			Entity entity = scene.Get().FindEntityByName("Spawned");
			REQUIRE(entity);
			CHECK(spawned.Value["Id"] == std::to_string(static_cast<uint64_t>(entity.GetUUID())));
			CHECK(entity.GetTransform().Translation == glm::vec3(1.0f, 2.0f, 3.0f));

			const PluginCallResult invalid = registry.InvokeEditorCommand("plugin.testPlugin.spawn", nlohmann::json::object());
			CHECK_FALSE(invalid.Succeeded);
			CHECK(invalid.ExceptionType == "KeyNotFoundException");
			CHECK(registry.InvokeEditorCommand("plugin.testPlugin.describe", nullptr).Value["Name"] == "TestPlugin");

			const nlohmann::json arguments = nlohmann::json::parse(R"([1, 2.5, "text", true, null, {"a": [1, {"b": false}]}])");
			CHECK(CallValue("TestPlugin.Echo", arguments) == arguments);

			// Key mirrors KeyCodes.h.
			const nlohmann::json keys = CallValue("TestPlugin.KeyCodes");
			CHECK(keys.size() == std::size(AllKeyCodes));
			for (const KeyCode key : AllKeyCodes)
			{
				const std::string name(KeyCodeToString(key));
				INFO("Key " << name);
				REQUIRE(keys.contains(name));
				CHECK(keys[name].get<int>() == static_cast<int>(key));
			}

			// Registering from a handler; names are unique.
			CallValue("TestPlugin.RegisterLate");
			CHECK(registry.FindScriptFunction("TestPlugin.Late"));
			const PluginCallResult twice = Call("TestPlugin.RegisterLate");
			CHECK_FALSE(twice.Succeeded);
			CHECK(twice.Error.find("already registered by plugin 'TestPlugin'") != std::string::npos);
		}

		TEST_CASE("DotNet: Lua scripts call plugin functions with Plugins.Call")
		{
			ScopedTestPlugin plugin;
			ScriptingFixture fixture;
			fixture.Start();
			CHECK(fixture.Run("return Plugins.Call('TestPlugin.Add', 2, 3)") == "5");
			CHECK(fixture.Run("return Plugins.Call('TestPlugin.Add', 0.25, 0.5)") == "0.75");
			CHECK(fixture.Run("return Plugins.Has('TestPlugin.Echo')") == "true");
			CHECK(fixture.Run("local r = Plugins.Call('TestPlugin.Echo', {a = 1, b = {2, 3}}, 'x', Vec3(1, 2, 3)) return r[1].b[2] + r[3][3]") == "6.0");
			// The plugin acts on the calling script's scene.
			CHECK(fixture.Run("local e = Scene.CreateEntity('Target') return Plugins.Call('TestPlugin.FindId', 'Target') == e.id") == "true");
			CHECK(fixture.Run("return Plugins.Call('TestPlugin.FindId', 'Nobody')") == "nil");
			CHECK(fixture.RunExpectingError("Plugins.Call('TestPlugin.Fail')").find("Plugins.Call('TestPlugin.Fail'): InvalidOperationException: TestPlugin.Fail was called") != std::string::npos);

			// Keys injected into the application's input state.
			fixture.GetInput().InjectKey(KeyCode::Space, true);
			fixture.Step(1);
			CHECK(fixture.Run("return Plugins.Call('TestPlugin.Keys', 'Space').Down") == "true");

			REQUIRE(plugin.Unload());
			CHECK(fixture.Run("return Plugins.Has('TestPlugin.Echo')") == "false");
			CHECK(fixture.RunExpectingError("Plugins.Call('TestPlugin.Add', 1, 2)").find("no plugin function is named 'TestPlugin.Add'") != std::string::npos);
		}

		TEST_CASE("DotNet: Physics.Raycast hits colliders of the playing scene")
		{
			ScopedTestPlugin plugin;
			Scene scene("Raycast");
			Entity box = scene.CreateEntity("Box");
			box.AddComponent<BoxColliderComponent>();
			scene.OnRuntimeStart();
			StepFrames(scene, 1);

			// Outside a callback the context scene is the most recently started one.
			const nlohmann::json hit = CallValue("TestPlugin.Raycast", nlohmann::json::parse("[[0, 5, 0], [0, -1, 0], 10]"));
			const nlohmann::json miss = CallValue("TestPlugin.Raycast", nlohmann::json::parse("[[3, 5, 0], [0, -1, 0], 10]"));
			scene.OnRuntimeStop();
			CHECK(miss.is_null());
			REQUIRE(hit.is_object());
			CHECK(hit["Entity"] == std::to_string(static_cast<uint64_t>(box.GetUUID())));
			CHECK(hit["Point"][1].get<double>() == doctest::Approx(0.5).epsilon(1e-4));
			CHECK(hit["Normal"] == nlohmann::json::parse("[0.0, 1.0, 0.0]"));
			CHECK(hit["Distance"].get<double>() == doctest::Approx(4.5).epsilon(1e-4));
		}
	}

}
