#include "Scripting/LuaTestRunner.h"

#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/SceneAsset.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Navigation/NavMeshBuilder.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaComponentProxy.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaErrorHandler.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

#include <algorithm>

namespace Melaphyre::Tests {

	namespace {

		char s_StepTag;

		// State the test-only Test namespace works on (upvalue 1 of its functions).
		struct LuaTestDriver
		{
			ScriptingFixture& Fixture;
			uint32_t QuitRequests = 0;
			int32_t LastQuitExitCode = 0;
			uint64_t LogStart = 0;
			uint64_t NextHandle = 0x7E57000;
			// Host services the tests drive (Screen, cursor, Scene.Load).
			uint32_t CursorRequests = 0;
			CursorState LastCursor;
			bool SceneHostFails = false;
			uint32_t SceneLoads = 0;
			AssetHandle LastSceneLoad = 0;
			// Memory assets made by Test.Make* helpers, removed after the file.
			std::vector<AssetHandle> MemoryAssets;
		};

		// Counts Application.Quit() requests (and keeps the last exit code) while a file runs.
		class QuitHandlerScope
		{
		public:
			explicit QuitHandlerScope(LuaTestDriver& driver)
			{
				auto recordQuit = [&driver](int32_t exitCode) {
					driver.QuitRequests++;
					driver.LastQuitExitCode = exitCode;
				};
				ScriptEngine::SetQuitHandler(recordQuit);
			}

			~QuitHandlerScope()
			{
				ScriptEngine::SetQuitHandler({});
			}

			QuitHandlerScope(const QuitHandlerScope&) = delete;
			QuitHandlerScope& operator=(const QuitHandlerScope&) = delete;
		};

		// Installs the host handlers of the test run and restores the defaults afterwards, so no state
		// leaks into other tests (handlers capture the driver).
		class HostScope
		{
		public:
			explicit HostScope(LuaTestDriver& driver)
				: m_Driver(driver)
			{
				// A fixed screen, whatever the active project says.
				ScriptEngine::SetScreenSize(ScriptScreenSize{ 800, 600 });
				auto recordCursor = [&driver](const CursorState& state) {
					driver.CursorRequests++;
					driver.LastCursor = state;
				};
				ScriptEngine::SetCursorHandler(recordCursor);
			}

			~HostScope()
			{
				ScriptEngine::SetSceneLoadHandler({});
				ScriptEngine::SetCursorHandler({});
				ScriptEngine::ResetHostRequests();
				ScriptEngine::SetScreenSize(std::nullopt);
				// Graphics.* quality settings are process-wide.
				Renderer::SetRenderSettings({});
				for (AssetHandle handle : m_Driver.MemoryAssets)
					AssetManager::RemoveMemoryAsset(handle);
			}

			HostScope(const HostScope&) = delete;
			HostScope& operator=(const HostScope&) = delete;
		private:
			LuaTestDriver& m_Driver;
		};

		LuaTestDriver& Driver(lua_State* L)
		{
			return *static_cast<LuaTestDriver*>(lua_touserdata(L, lua_upvalueindex(1)));
		}

		lua_Integer CheckInteger(lua_State* L, int index, std::string_view what)
		{
			if (!lua_isinteger(L, index))
				ScriptRaise(L, "Test.{} expects an integer argument {}", what, index);
			return lua_tointeger(L, index);
		}

		bool CheckBool(lua_State* L, int index, std::string_view what)
		{
			if (lua_type(L, index) != LUA_TBOOLEAN)
				ScriptRaise(L, "Test.{} expects a boolean argument {}", what, index);
			return lua_toboolean(L, index) != 0;
		}

		Entity CheckEntity(lua_State* L, int index, std::string_view what)
		{
			ScriptEntity* entity = ToScriptEntity(L, index);
			if (!entity)
				ScriptRaise(L, "Test.{} expects an Entity argument {}", what, index);
			return ResolveEntity(L, *entity, what);
		}

		// Test.StepFrames(n): the driver advances the scene n frames, then resumes the test.
		int StepFrames(lua_State* L)
		{
			const lua_Integer frames = lua_isnoneornil(L, 1) ? 1 : CheckInteger(L, 1, "StepFrames");
			if (frames < 0 || frames > 100000)
				ScriptRaise(L, "Test.StepFrames: {} frames is out of range", frames);
			if (!lua_isyieldable(L))
				ScriptRaise(L, "Test.StepFrames must be called from the test body, not from a callback or a coroutine");
			lua_pushlightuserdata(L, &s_StepTag);
			lua_pushinteger(L, frames);
			return lua_yield(L, 2);
		}

		int InjectKey(lua_State* L)
		{
			Driver(L).Fixture.GetInput().InjectKey(static_cast<KeyCode>(CheckInteger(L, 1, "InjectKey")), CheckBool(L, 2, "InjectKey"));
			return 0;
		}

		int InjectMouseButton(lua_State* L)
		{
			Driver(L).Fixture.GetInput().InjectMouseButton(static_cast<MouseCode>(CheckInteger(L, 1, "InjectMouseButton")), CheckBool(L, 2, "InjectMouseButton"));
			return 0;
		}

		int InjectMousePosition(lua_State* L)
		{
			Driver(L).Fixture.GetInput().InjectMousePosition(glm::vec2(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2))));
			return 0;
		}

		int InjectMouseScroll(lua_State* L)
		{
			Driver(L).Fixture.GetInput().InjectMouseScroll(glm::vec2(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2))));
			return 0;
		}

		int InjectGamepadButton(lua_State* L)
		{
			const auto gamepad = static_cast<uint32_t>(CheckInteger(L, 1, "InjectGamepadButton"));
			Driver(L).Fixture.GetInput().InjectGamepadButton(gamepad, static_cast<GamepadButton>(CheckInteger(L, 2, "InjectGamepadButton")), CheckBool(L, 3, "InjectGamepadButton"));
			return 0;
		}

		int InjectGamepadAxis(lua_State* L)
		{
			const auto gamepad = static_cast<uint32_t>(CheckInteger(L, 1, "InjectGamepadAxis"));
			Driver(L).Fixture.GetInput().InjectGamepadAxis(gamepad, static_cast<GamepadAxis>(CheckInteger(L, 2, "InjectGamepadAxis")), static_cast<float>(luaL_checknumber(L, 3)));
			return 0;
		}

		int ReleaseGamepad(lua_State* L)
		{
			Driver(L).Fixture.GetInput().ReleaseInjectedGamepad(static_cast<uint32_t>(CheckInteger(L, 1, "ReleaseGamepad")));
			return 0;
		}

		int ComponentNames(lua_State* L)
		{
			lua_newtable(L);
			lua_Integer index = 1;
			for (const ComponentInfo* component : ComponentRegistry::GetAll())
			{
				if (!IsScriptableComponent(*component))
					continue;
				lua_pushstring(L, component->Name.c_str());
				lua_rawseti(L, -2, index++);
			}
			return 1;
		}

		// Test.LogContains(fragment): a log message since the file started contains the text.
		int LogContains(lua_State* L)
		{
			const std::string fragment(luaL_checkstring(L, 1));
			bool found = false;
			if (const Ref<LogBuffer>& buffer = Log::GetBuffer())
			{
				for (const LogEntry& entry : buffer->GetEntriesAfter(Driver(L).LogStart))
					found = found || entry.Message.find(fragment) != std::string::npos;
			}
			lua_pushboolean(L, found ? 1 : 0);
			return 1;
		}

		// Test.QuitRequests(): the number of Application.Quit() requests and the last exit code.
		int QuitRequests(lua_State* L)
		{
			lua_pushinteger(L, static_cast<lua_Integer>(Driver(L).QuitRequests));
			lua_pushinteger(L, static_cast<lua_Integer>(Driver(L).LastQuitExitCode));
			return 2;
		}

		int SetEditor(lua_State* L)
		{
			ScriptEngine::SetEditor(CheckBool(L, 1, "SetEditor"));
			return 0;
		}

		int DebugLineCount(lua_State* L)
		{
			lua_pushinteger(L, static_cast<lua_Integer>(Driver(L).Fixture.GetSystem().GetDebugLines().size()));
			return 1;
		}

		int InstanceCount(lua_State* L)
		{
			lua_pushinteger(L, static_cast<lua_Integer>(Driver(L).Fixture.GetSystem().GetInstanceCount()));
			return 1;
		}

		// Test.MakePrefab(entity [, path]): a prefab asset copied from the entity's subtree.
		int MakePrefab(lua_State* L)
		{
			LuaTestDriver& driver = Driver(L);
			Entity entity = CheckEntity(L, 1, "MakePrefab");
			const AssetHandle handle = driver.NextHandle++;
			Ref<Prefab> prefab = Prefab::CreateFromEntity(entity, handle);
			driver.Fixture.GetAssets().SetPrefab(handle, prefab, lua_isstring(L, 2) ? std::string(lua_tostring(L, 2)) : std::string());
			sol::stack::push(L, ScriptAsset{ handle, AssetType::Prefab });
			return 1;
		}

		// Test.MakeAudioClip(seconds): a mono 48 kHz clip (a constant tone) registered as a memory
		// asset, so AudioSource methods can play it through the engine's asset-backed clip provider.
		int MakeAudioClip(lua_State* L)
		{
			const double seconds = luaL_checknumber(L, 1);
			if (!(seconds > 0.0 && seconds <= 60.0))
				return luaL_error(L, "MakeAudioClip: the length must be in (0, 60] seconds");

			constexpr uint32_t SampleRate = 48000;
			std::vector<float> samples(static_cast<size_t>(seconds * SampleRate), 0.25f);
			Result<Ref<AudioClip>> clip = AudioClip::CreateFromSamples(std::move(samples), 1, SampleRate, "TestTone");
			if (clip.IsError())
				return luaL_error(L, "MakeAudioClip: %s", clip.GetError().c_str());

			const AssetHandle handle = AssetManager::AddMemoryAsset(*clip);
			Driver(L).MemoryAssets.push_back(handle);
			sol::stack::push(L, ScriptAsset{ handle, AssetType::AudioClip });
			return 1;
		}

		// Test.BakeNavMesh(entity): bakes the entity's NavMeshSurface from its scene's colliders into a memory
		// asset, assigns it, and returns the polygon count (what navigation.bake does, without files).
		int BakeNavMesh(lua_State* L)
		{
			Entity entity = CheckEntity(L, 1, "BakeNavMesh");
			if (!entity.HasComponent<NavMeshSurfaceComponent>())
				return luaL_error(L, "BakeNavMesh: the entity has no NavMeshSurface");
			const NavMeshInputGeometry geometry = CollectNavMeshGeometry(entity, {});
			Result<Ref<NavMeshData>> baked = BakeNavMesh(geometry, MakeNavMeshBakeSettings(entity.GetComponent<NavMeshSurfaceComponent>()));
			if (baked.IsError())
				return luaL_error(L, "BakeNavMesh: %s", baked.GetError().c_str());
			const AssetHandle handle = AssetManager::AddMemoryAsset(*baked);
			Driver(L).MemoryAssets.push_back(handle);
			entity.GetComponent<NavMeshSurfaceComponent>().NavMeshData = handle;
			lua_pushinteger(L, static_cast<lua_Integer>((*baked)->GetPolygonCount()));
			return 1;
		}

		// Test.MakeSurfaceShader(source): a surface shader (a memory asset) with the source's declarations and
		// no compiled programs: enough for parameters, without the shader compiler.
		int MakeSurfaceShader(lua_State* L)
		{
			const SurfaceShaderSource source = SurfaceShaderSource::Parse(luaL_checkstring(L, 1));
			if (!source.Errors.empty())
				return luaL_error(L, "MakeSurfaceShader: %s", source.Errors[0].Format("source").c_str());
			const AssetHandle handle = AssetManager::AddMemoryAsset(CreateRef<SurfaceShader>("Assets/Test.hlsl", source.Properties, std::vector<SurfaceShaderDiagnostic>()));
			Driver(L).MemoryAssets.push_back(handle);
			sol::stack::push(L, ScriptAsset{ handle, AssetType::SurfaceShader });
			return 1;
		}

		// Test.MakeAnimatorController(): a controller (memory assets) for a rig Rig/Root/Tip below the
		// Animator, Tip at (0, 1, 0). States: "Bend" (default; Tip turns 0 -> 90 degrees about Z in 1 s, Root
		// moves to (0, 0, 2): Root is the root-motion node) and "Raise" (Tip moves (0, 1, 0) -> (0, 3, 0) in
		// 1 s). Parameters Speed (Float), Count (Int), Ready (Bool) and Go (Trigger); Go crossfades Bend ->
		// Raise in 0.5 s.
		int MakeAnimatorController(lua_State* L)
		{
			const auto linear = [](std::vector<std::string> path, AnimationProperty property, glm::vec4 from, glm::vec4 to) {
				AnimationChannel channel;
				channel.TargetPath = std::move(path);
				channel.Property = property;
				channel.Times = { 0.0f, 1.0f };
				channel.Values = { from, to };
				return channel;
			};
			const glm::vec4 quarterZ(0.0f, 0.0f, 0.70710678f, 0.70710678f);
			Ref<AnimationClip> bend = CreateRef<AnimationClip>(std::vector<AnimationChannel>{ linear({ "Rig", "Root", "Tip" }, AnimationProperty::Rotation, glm::vec4(0, 0, 0, 1), quarterZ),
																   linear({ "Rig", "Root" }, AnimationProperty::Translation, glm::vec4(0.0f), glm::vec4(0, 0, 2, 0)) },
				"Bend");
			bend->SetRootMotion({ "Rig", "Root" }, 1, AnimationClip::NoChannel);
			Ref<AnimationClip> raise = CreateRef<AnimationClip>(std::vector<AnimationChannel>{ linear({ "Rig", "Root", "Tip" }, AnimationProperty::Translation, glm::vec4(0, 1, 0, 0), glm::vec4(0, 3, 0, 0)) }, "Raise");

			LuaTestDriver& driver = Driver(L);
			AnimatorControllerData data;
			data.Parameters = { { "Speed", AnimatorParameterType::Float, 0.0 }, { "Count", AnimatorParameterType::Int, 0.0 }, { "Ready", AnimatorParameterType::Bool, 0.0 }, { "Go", AnimatorParameterType::Trigger, 0.0 } };
			for (const auto& [name, clip] : { std::pair{ "Bend", bend }, std::pair{ "Raise", raise } })
			{
				const AssetHandle handle = AssetManager::AddMemoryAsset(clip);
				driver.MemoryAssets.push_back(handle);
				data.States.push_back({ name, handle, 1.0f, true, "" });
			}
			AnimatorTransition go;
			go.From = "Bend";
			go.To = "Raise";
			go.Duration = 0.5f;
			go.Conditions = { { "Go", AnimatorConditionMode::If, 0.0 } };
			data.Transitions = { go };
			if (Result<void> normalized = data.Normalize(nullptr); normalized.IsError())
				return luaL_error(L, "MakeAnimatorController: %s", normalized.GetError().c_str());
			const AssetHandle handle = AssetManager::AddMemoryAsset(CreateRef<AnimatorController>(std::move(data), "TestController"));
			driver.MemoryAssets.push_back(handle);
			sol::stack::push(L, ScriptAsset{ handle, AssetType::AnimatorController });
			return 1;
		}

		// Test.MakeScene(): a scene asset (a memory asset without a file) for Scene.Load.
		int MakeScene(lua_State* L)
		{
			const AssetHandle handle = AssetManager::AddMemoryAsset(CreateRef<SceneAsset>(std::filesystem::path(), std::string()));
			Driver(L).MemoryAssets.push_back(handle);
			sol::stack::push(L, ScriptAsset{ handle, AssetType::Scene });
			return 1;
		}

		// Test.SetScreenSize(width, height): the view size the host reports.
		int SetScreenSize(lua_State* L)
		{
			const lua_Integer width = CheckInteger(L, 1, "SetScreenSize");
			const lua_Integer height = CheckInteger(L, 2, "SetScreenSize");
			if (width < 0 || height < 0 || width > 65536 || height > 65536)
				ScriptRaise(L, "Test.SetScreenSize: the size is out of range");
			ScriptEngine::SetScreenSize(ScriptScreenSize{ static_cast<uint32_t>(width), static_cast<uint32_t>(height) });
			return 0;
		}

		// Test.CursorRequests(): how often the cursor handler ran, and the last state it received.
		int CursorRequests(lua_State* L)
		{
			const LuaTestDriver& driver = Driver(L);
			constexpr const char* lockModes[] = { "None", "Locked", "Confined" };
			lua_pushinteger(L, static_cast<lua_Integer>(driver.CursorRequests));
			lua_pushboolean(L, driver.LastCursor.Visible ? 1 : 0);
			lua_pushstring(L, lockModes[static_cast<size_t>(driver.LastCursor.LockMode) % std::size(lockModes)]);
			return 3;
		}

		// Test.SetSceneHost(installed [, fails]): installs a Scene.Load handler that records requests
		// (or rejects them), or removes it.
		int SetSceneHost(lua_State* L)
		{
			LuaTestDriver& driver = Driver(L);
			driver.SceneHostFails = !lua_isnoneornil(L, 2) && CheckBool(L, 2, "SetSceneHost");
			if (!CheckBool(L, 1, "SetSceneHost"))
			{
				ScriptEngine::SetSceneLoadHandler({});
				return 0;
			}
			auto recordLoad = [&driver](const SceneLoadRequest& request) -> Result<void> {
				if (driver.SceneHostFails)
					return Error("the host refused");
				driver.SceneLoads++;
				driver.LastSceneLoad = request.Scene;
				return {};
			};
			ScriptEngine::SetSceneLoadHandler(recordLoad);
			return 0;
		}

		// Test.SceneLoads(): the number of accepted Scene.Load requests and the last scene's id.
		int SceneLoads(lua_State* L)
		{
			const LuaTestDriver& driver = Driver(L);
			lua_pushinteger(L, static_cast<lua_Integer>(driver.SceneLoads));
			const std::string id = fmt::format("{}", static_cast<uint64_t>(driver.LastSceneLoad));
			lua_pushlstring(L, id.data(), id.size());
			return 2;
		}

		// Test.VoiceCount(): voices the scene's audio system plays.
		int VoiceCount(lua_State* L)
		{
			AudioSystem* audio = Driver(L).Fixture.GetScene().GetSystem<AudioSystem>();
			lua_pushinteger(L, audio ? static_cast<lua_Integer>(audio->GetVoiceCount()) : 0);
			return 1;
		}

		// Test.AssetVersion(assetOrMaterial): the asset manager's version of the asset.
		int AssetVersion(lua_State* L)
		{
			std::optional<ScriptAsset> asset = ToAssetReference(L, 1);
			if (!asset)
				ScriptRaise(L, "Test.AssetVersion expects an Asset or a Material");
			lua_pushinteger(L, static_cast<lua_Integer>(AssetManager::GetActive().GetAssetVersion(asset->Handle)));
			return 1;
		}

		// Test.MaterialCount(): materials the scene's scripts created.
		int MaterialCount(lua_State* L)
		{
			lua_pushinteger(L, static_cast<lua_Integer>(Driver(L).Fixture.GetSystem().GetMaterials().GetCount()));
			return 1;
		}

		// Test.AddScript(path, source): adds a script asset and returns its id.
		int AddScriptAsset(lua_State* L)
		{
			LuaTestDriver& driver = Driver(L);
			const AssetHandle handle = driver.NextHandle++;
			driver.Fixture.GetAssets().SetScript(handle, luaL_checkstring(L, 1), luaL_checkstring(L, 2));
			const std::string id = fmt::format("{}", static_cast<uint64_t>(handle));
			lua_pushlstring(L, id.data(), id.size());
			return 1;
		}

		ScriptContactPhase CheckPhase(lua_State* L, int index)
		{
			const std::string_view phase = LuaStringView(L, index);
			if (phase == "Enter")
				return ScriptContactPhase::Enter;
			if (phase == "Stay")
				return ScriptContactPhase::Stay;
			if (phase == "Exit")
				return ScriptContactPhase::Exit;
			ScriptRaise(L, "phase must be \"Enter\", \"Stay\" or \"Exit\"");
		}

		// Test.Collide(self, other, phase): delivers a collision to self's behaviours.
		int Collide(lua_State* L)
		{
			ScriptCollision collision;
			collision.Self = CheckEntity(L, 1, "Collide").GetHandle();
			collision.Other = CheckEntity(L, 2, "Collide").GetHandle();
			collision.Phase = CheckPhase(L, 3);
			collision.Point = glm::vec3(1.0f, 2.0f, 3.0f);
			collision.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
			collision.Impulse = glm::vec3(0.0f, 5.0f, 0.0f);
			collision.RelativeVelocity = glm::vec3(0.0f, -2.0f, 0.0f);
			Driver(L).Fixture.GetSystem().DispatchCollision(collision);
			return 0;
		}

		int Trigger(lua_State* L)
		{
			ScriptTrigger trigger;
			trigger.Self = CheckEntity(L, 1, "Trigger").GetHandle();
			trigger.Other = CheckEntity(L, 2, "Trigger").GetHandle();
			trigger.Phase = CheckPhase(L, 3);
			Driver(L).Fixture.GetSystem().DispatchTrigger(trigger);
			return 0;
		}

		// Test.Fault(entity, scriptIndex): the error that stopped the behaviour, or nil.
		int Fault(lua_State* L)
		{
			Entity entity = CheckEntity(L, 1, "Fault");
			const ScriptError* error = Driver(L).Fixture.GetSystem().GetInstanceFault(entity, static_cast<size_t>(CheckInteger(L, 2, "Fault") - 1));
			if (!error)
				lua_pushnil(L);
			else
				lua_pushstring(L, error->ToString().c_str());
			return 1;
		}

		void PublishTestNamespace(LuaContext& context, LuaTestDriver& driver)
		{
			static const luaL_Reg functions[] = {
				{ "StepFrames", &StepFrames },
				{ "InjectKey", &InjectKey },
				{ "InjectMouseButton", &InjectMouseButton },
				{ "InjectMousePosition", &InjectMousePosition },
				{ "InjectMouseScroll", &InjectMouseScroll },
				{ "InjectGamepadButton", &InjectGamepadButton },
				{ "InjectGamepadAxis", &InjectGamepadAxis },
				{ "ReleaseGamepad", &ReleaseGamepad },
				{ "ComponentNames", &ComponentNames },
				{ "LogContains", &LogContains },
				{ "QuitRequests", &QuitRequests },
				{ "SetEditor", &SetEditor },
				{ "DebugLineCount", &DebugLineCount },
				{ "InstanceCount", &InstanceCount },
				{ "MakePrefab", &MakePrefab },
				{ "MakeAudioClip", &MakeAudioClip },
				{ "MakeSurfaceShader", &MakeSurfaceShader },
				{ "BakeNavMesh", &BakeNavMesh },
				{ "MakeAnimatorController", &MakeAnimatorController },
				{ "MakeScene", &MakeScene },
				{ "SetScreenSize", &SetScreenSize },
				{ "CursorRequests", &CursorRequests },
				{ "SetSceneHost", &SetSceneHost },
				{ "SceneLoads", &SceneLoads },
				{ "VoiceCount", &VoiceCount },
				{ "AssetVersion", &AssetVersion },
				{ "MaterialCount", &MaterialCount },
				{ "AddScript", &AddScriptAsset },
				{ "Collide", &Collide },
				{ "Trigger", &Trigger },
				{ "Fault", &Fault },
			};
			lua_State* L = context.GetState();
			lua_createtable(L, 0, static_cast<int>(std::size(functions)));
			for (const luaL_Reg& function : functions)
			{
				lua_pushlightuserdata(L, &driver);
				lua_pushcclosure(L, function.func, 1);
				lua_setfield(L, -2, function.name);
			}
			context.SetSandboxGlobal("Test");
		}

		std::string ChunkName(const std::filesystem::path& file)
		{
			return "Lua/" + std::filesystem::relative(file, GetLuaTestDirectory()).generic_string();
		}

		std::filesystem::path SourceFile(const std::string& chunkFile)
		{
			if (chunkFile.rfind("Lua/", 0) == 0)
				return GetLuaTestDirectory() / chunkFile.substr(4);
			return chunkFile;
		}

		struct PhaseResult
		{
			bool Passed = true;
			ScriptError Error;
		};

		// Runs Harness[function](index) as a coroutine, stepping the scene whenever it yields.
		PhaseResult RunPhase(LuaContext& context, ScriptingFixture& fixture, int harnessRef, const char* function, int index)
		{
			PhaseResult result;
			lua_State* L = context.GetState();
			lua_State* thread = nullptr;
			int threadRef = LUA_NOREF;
			const bool created = context.ProtectedInvoke([&](lua_State* S) -> int {
				thread = lua_newthread(S);
				threadRef = luaL_ref(S, LUA_REGISTRYINDEX);
				lua_rawgeti(S, LUA_REGISTRYINDEX, harnessRef);
				lua_getfield(S, -1, function);
				lua_pushinteger(S, index);
				lua_xmove(S, thread, 2);
				lua_pop(S, 1);
				return 0;
			}, result.Error);
			if (!created)
			{
				result.Passed = false;
				return result;
			}

			int argumentCount = 1;
			while (true)
			{
				int resultCount = 0;
				int status = LUA_OK;
				{
					LuaBudgetScope budget(context.GetBudget());
					status = lua_resume(thread, L, argumentCount, &resultCount);
				}
				argumentCount = 0;
				if (status == LUA_YIELD)
				{
					lua_Integer frames = 1;
					if (resultCount >= 2 && lua_touserdata(thread, -resultCount) == &s_StepTag)
						frames = lua_tointeger(thread, -resultCount + 1);
					lua_pop(thread, resultCount);
					fixture.Step(static_cast<uint32_t>(frames));
					continue;
				}
				if (status != LUA_OK)
				{
					result.Passed = false;
					LuaErrorHandler::CollectFromThread(thread, status, result.Error);
				}
				break;
			}
			lua_closethread(thread, L);
			luaL_unref(L, LUA_REGISTRYINDEX, threadRef);
			return result;
		}

	}

	std::filesystem::path GetLuaTestDirectory()
	{
		return std::filesystem::path(MP_TEST_LUA_DIR);
	}

	std::vector<std::filesystem::path> FindLuaTestFiles()
	{
		std::vector<std::filesystem::path> files;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(GetLuaTestDirectory()))
		{
			const std::string name = entry.path().filename().string();
			if (entry.is_regular_file() && name.size() > 9 && name.ends_with(".test.lua"))
				files.push_back(entry.path());
		}
		std::sort(files.begin(), files.end());
		return files;
	}

	LuaTestRun RunLuaTestFile(const std::filesystem::path& file, bool recordCoverage)
	{
		LuaTestRun run;
		ScriptSettings settings = ScriptingFixture::DefaultSettings();
		settings.RecordApiCoverage = recordCoverage;
		ScriptingFixture fixture(settings);
		LuaTestDriver driver{ fixture };
		driver.LogStart = Log::GetBuffer() ? Log::GetBuffer()->GetLatestSequence() : 0;
		QuitHandlerScope quitHandler(driver);
		HostScope host(driver);
		ScriptEngine::SetEditor(false);

		// Helper behaviours and modules: Lua/Scripts/X.lua is Assets/Scripts/X.lua.
		const std::filesystem::path scripts = GetLuaTestDirectory() / "Scripts";
		for (const auto& entry : std::filesystem::recursive_directory_iterator(scripts))
		{
			if (!entry.is_regular_file() || entry.path().extension() != ".lua")
				continue;
			Result<std::string> source = FileSystem::ReadText(entry.path());
			if (source.IsError())
			{
				run.LoadError = source.GetError();
				return run;
			}
			fixture.AddScriptAt("Assets/Scripts/" + std::filesystem::relative(entry.path(), scripts).generic_string(), *source);
		}

		Result<std::string> harnessSource = FileSystem::ReadText(GetLuaTestDirectory() / "Harness" / "Harness.lua");
		Result<std::string> testSource = FileSystem::ReadText(file);
		if (harnessSource.IsError() || testSource.IsError())
		{
			run.LoadError = harnessSource.IsError() ? harnessSource.GetError() : testSource.GetError();
			return run;
		}

		fixture.Start();
		LuaContext* context = fixture.GetSystem().GetLuaContext();
		if (!context)
		{
			run.LoadError = "the scene's Lua state could not be created";
			return run;
		}

		int harnessRef = LUA_NOREF;
		ScriptError error;
		const bool loaded = context->ProtectedInvoke([&](lua_State* L) -> int {
			context->LoadChunk(L, *harnessSource, "Lua/Harness/Harness.lua");
			lua_call(L, 0, 1);
			for (const char* name : { "describe", "it", "beforeEach", "afterEach", "expect" })
			{
				lua_getfield(L, -1, name);
				context->SetSandboxGlobal(name);
			}
			harnessRef = luaL_ref(L, LUA_REGISTRYINDEX);
			PublishTestNamespace(*context, driver);
			context->LoadChunk(L, *testSource, ChunkName(file));
			lua_call(L, 0, 0);
			return 0;
		}, error);
		if (!loaded)
		{
			run.LoadError = error.ToString() + "\n" + error.Traceback;
			return run;
		}

		int count = 0;
		context->ProtectedInvoke([&](lua_State* L) -> int {
			lua_rawgeti(L, LUA_REGISTRYINDEX, harnessRef);
			lua_getfield(L, -1, "count");
			lua_call(L, 0, 1);
			count = static_cast<int>(lua_tointeger(L, -1));
			lua_pop(L, 2);
			return 0;
		}, error);

		for (int index = 1; index <= count; index++)
		{
			LuaTestResult result;
			context->ProtectedInvoke([&](lua_State* L) -> int {
				lua_rawgeti(L, LUA_REGISTRYINDEX, harnessRef);
				lua_getfield(L, -1, "info");
				lua_pushinteger(L, index);
				lua_call(L, 1, 2);
				result.Suite = std::string(LuaStringView(L, -2));
				result.Name = std::string(LuaStringView(L, -1));
				lua_pop(L, 3);
				return 0;
			}, error);

			PhaseResult body = RunPhase(*context, fixture, harnessRef, "run", index);
			PhaseResult cleanup = RunPhase(*context, fixture, harnessRef, "cleanup", index);
			const PhaseResult& failure = !body.Passed ? body : cleanup;
			if (!body.Passed || !cleanup.Passed)
			{
				result.Passed = false;
				result.Message = failure.Error.Message + (failure.Error.Traceback.empty() ? "" : "\n" + failure.Error.Traceback);
				result.File = SourceFile(failure.Error.File);
				result.Line = failure.Error.Line;
			}
			run.Results.push_back(std::move(result));
		}

		run.Coverage = context->GetCoverageCounts();
		run.CoverageLabels = context->GetApiRegistry().GetCoverageLabels();
		return run;
	}

}
