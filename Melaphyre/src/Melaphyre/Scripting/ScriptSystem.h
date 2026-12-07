#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Reflection/Value.h"
#include "Melaphyre/Scene/SceneSystem.h"
#include "Melaphyre/Scripting/ScriptError.h"
#include "Melaphyre/Scripting/ScriptMaterials.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct lua_State;

namespace Melaphyre {

	class ScriptPhysicsBridge;
	class TweenRunner;
	class ScriptUIBridge;
	class ScriptNetworkBridge;

	class IScriptAssetProvider;
	class LuaContext;
	class LuaCoroutineScheduler;
	class ScriptClass;
	struct ScriptSource;

	// Scripts run before the systems with the default order 0 (physics steps after OnFixedUpdate).
	inline constexpr int32_t ScriptSystemOrder = -100;

	// The lifecycle methods a behaviour may implement (Docs/Architecture.md §4.11).
	enum class ScriptMethod : uint8_t
	{
		OnCreate = 0,
		OnStart,
		OnUpdate,
		OnFixedUpdate,
		OnLateUpdate,
		OnEnable,
		OnDisable,
		OnDestroy,
		OnCollisionEnter,
		OnCollisionStay,
		OnCollisionExit,
		OnTriggerEnter,
		OnTriggerStay,
		OnTriggerExit,
		OnJointBreak,
		Count
	};

	std::string_view ScriptMethodName(ScriptMethod method);

	// Lua's view of the clock: values of the current frame.
	struct ScriptTime
	{
		double Time = 0.0;             // scaled seconds since the scene started
		double UnscaledTime = 0.0;
		float DeltaTime = 0.0f;        // scaled seconds of this frame
		float UnscaledDeltaTime = 0.0f;
		float FixedDeltaTime = 1.0f / 60.0f;
		uint64_t FrameCount = 0;
		bool InFixedUpdate = false;    // Time.deltaTime is the fixed step inside OnFixedUpdate
	};

	// A line drawn by Debug.DrawLine and friends, for the renderer's debug overlay.
	struct ScriptDebugLine
	{
		glm::vec3 From = glm::vec3(0.0f);
		glm::vec3 To = glm::vec3(0.0f);
		glm::vec4 Color = glm::vec4(1.0f);
		float RemainingTime = 0.0f; // the line is removed at the start of the frame after this reaches 0
	};

	enum class ScriptContactPhase : uint8_t
	{
		Enter = 0,
		Stay,
		Exit
	};

	// A contact as one side sees it (physics delivers both sides with the normal flipped for B).
	struct ScriptCollision
	{
		ScriptContactPhase Phase = ScriptContactPhase::Enter;
		entt::entity Self = entt::null;
		entt::entity Other = entt::null;
		glm::vec3 Point = glm::vec3(0.0f);
		glm::vec3 Normal = glm::vec3(0.0f); // points away from Other
		glm::vec3 Impulse = glm::vec3(0.0f);
		glm::vec3 RelativeVelocity = glm::vec3(0.0f);
	};

	struct ScriptTrigger
	{
		ScriptContactPhase Phase = ScriptContactPhase::Enter;
		entt::entity Self = entt::null;
		entt::entity Other = entt::null;
	};

	// A joint of Self that broke (Docs/Design/Joints.md §5).
	struct ScriptJointBreak
	{
		entt::entity Self = entt::null;
		std::string_view Joint;                 // the component name ("HingeJoint")
		entt::entity Connected = entt::null;    // null: the world
		float Force = 0.0f;
		float Torque = 0.0f;
	};

	// Who a behaviour instance is, for the debugger's stack frames and error contexts.
	struct ScriptInstanceInfo
	{
		std::string ClassName;  // "Player"
		std::string ScriptPath; // "Assets/Scripts/Player.lua"
		std::string EntityName; // "<destroyed>" once the entity is gone
		UUID EntityID = 0;
	};

	// Runs the Lua behaviours of a playing scene (Docs/Design/Scripting.md §8): one sandboxed Lua
	// state per running scene, created when the first script needs it and destroyed at
	// OnRuntimeStop, so every Play starts fresh. Instances are created in hierarchy order and
	// dispatched in creation order; errors fault only the failing instance (logged with file:line and
	// a traceback), never the engine.
	class ScriptSystem : public ISceneSystem
	{
	public:
		explicit ScriptSystem(Scene& scene);
		~ScriptSystem() override;

		ScriptSystem(const ScriptSystem&) = delete;
		ScriptSystem& operator=(const ScriptSystem&) = delete;

		// --- ISceneSystem -------------------------------------------------------------------
		void OnRuntimeStart() override;
		void OnRuntimeStop() override;
		void OnBeginFrame(Timestep timestep) override;
		void OnFixedUpdate(Timestep fixedTimestep) override;
		void OnUpdate(Timestep timestep) override;
		void OnLateUpdate(Timestep timestep) override;
		void OnPostUpdate(Timestep timestep) override;
		void OnEntityDestroyed(Entity entity) override;
		void OnComponentAdded(Entity entity, const ComponentInfo& component) override;
		void OnComponentRemoved(Entity entity, const ComponentInfo& component) override;

		// --- Integration --------------------------------------------------------------------
		// Collision and trigger callbacks (physics delivers each side separately, in a deterministic
		// order, on the main thread after the step).
		void DispatchCollision(const ScriptCollision& collision);
		void DispatchTrigger(const ScriptTrigger& trigger);
		void DispatchJointBreak(const ScriptJointBreak& jointBreak);
		// The bridge that delivers UI events to the behaviours and UI.AddListener listeners while the scene
		// runs with a UI system; null otherwise.
		ScriptUIBridge* GetUIBridge() { return m_UIBridge.get(); }
		// Stops scripting for the scene after a LuaPanic escaped a protected call (an engine bug): one
		// critical log line, and the Lua state is closed.
		void HandlePanic(const std::exception& exception);

		// Live property values of a running instance (the inspector during Play): the instance of
		// ScriptComponent.Scripts[scriptIndex] on `entity`.
		std::optional<Value> GetInstanceProperty(Entity entity, size_t scriptIndex, std::string_view name);
		Result<void> SetInstanceProperty(Entity entity, size_t scriptIndex, std::string_view name, const Value& value);
		// The error that stopped an instance, or null.
		const ScriptError* GetInstanceFault(Entity entity, size_t scriptIndex) const;
		// Number of live instances (created and not destroyed).
		size_t GetInstanceCount() const;

		// Runs `code` in a new environment of the scene's Lua state (console, tests).
		Result<std::vector<std::string>> Execute(std::string_view code, std::string_view chunkName = "console");

		// The scene's Lua state, created on first use; null if it could not be created (logged).
		LuaContext* GetLuaContext();
		// The scene's Lua state if it exists (never creates one): hosts read its API coverage before
		// the scene stops.
		LuaContext* GetExistingLuaContext() { return m_Context.get(); }
		Scene& GetScene() { return m_Scene; }
		const ScriptTime& GetTime() const { return m_Time; }
		const std::vector<ScriptDebugLine>& GetDebugLines() const { return m_DebugLines; }
		void AddDebugLine(const ScriptDebugLine& line);
		// Materials the scripts created; removed from the asset manager when the scene stops.
		ScriptMaterials& GetMaterials() { return m_Materials; }

		// --- Used by the Lua bindings (lua_State-level; run inside protected calls) -----------
		// Pushes the behaviour instance of `entity` whose class name or script path is `name`, or nil.
		void PushScript(lua_State* L, entt::entity entity, std::string_view name);
		// Adds a script entry and pushes its instance (nil while the entity is inactive). The property
		// overrides are the Lua table at `propertiesIndex` (0: none), checked against the schema.
		void AddScript(lua_State* L, entt::entity entity, AssetHandle script, int propertiesIndex);
		// Calls `method` on every enabled behaviour of `entity` with the `argumentCount` values on top
		// of the stack; errors fault the receiving instance, not the caller.
		void SendMessage(lua_State* L, entt::entity entity, std::string_view method, int argumentCount);
		// SendMessage to every enabled behaviour of the scene that implements `method`, in creation order
		// (scene-wide network events: OnPeerConnected, OnNetworkMessage, ...).
		void BroadcastMessage(lua_State* L, std::string_view method, int argumentCount);
		// Destroys `entity` after `delay` seconds of scaled time (0: at the end of the frame).
		void DestroyAfter(entt::entity entity, double delay);
		// Re-reads every entity's active state and runs OnEnable/OnDisable/OnCreate as needed.
		void RefreshActivation();

		// Behaviour methods: the instance behind `self` (a behaviour instance table), or 0.
		uint32_t FindInstanceId(lua_State* L, int selfIndex) const;
		// The instance exists and is neither faulted nor destroyed.
		bool IsInstanceAlive(uint32_t instanceId) const;
		bool IsInstanceEnabled(uint32_t instanceId) const;
		void SetInstanceEnabled(uint32_t instanceId, bool enabled);
		LuaCoroutineScheduler& GetCoroutines() { return *m_Coroutines; }
		// Tween.To / Tween.Value (exists while the scene's Lua state does).
		TweenRunner& GetTweens() { return *m_Tweens; }
		// Stops an instance after an error raised on its behalf: no further callbacks, coroutines
		// stopped, one log line.
		void Fault(uint32_t instanceId, std::string_view what, ScriptError error);
		// The class name of an instance and its entity, for error contexts.
		std::string DescribeInstance(uint32_t instanceId, std::string_view what) const;
		std::optional<ScriptInstanceInfo> GetInstanceInfo(uint32_t instanceId) const;
		// Whether the scene runs (OnRuntimeStart until OnRuntimeStop): its Lua state is debuggable.
		bool IsRunning() const { return m_Running; }
		// Script code is on the stack (an engine call into Lua has not returned): the scene must not be
		// stopped or replaced now.
		bool IsRunningScripts() const;

		// Around every call into a script instance (Docs/Design/Profiler.md §4): the profiler times it as
		// "<Class>.<Callback>" on the instance's entity, and Profiler.BeginSample samples the call leaves
		// open end when it returns (reported once per script and sample name).
		struct CoroutineCall
		{
		};
		class ScopedCall
		{
		public:
			ScopedCall(ScriptSystem& system, uint32_t instanceId, ScriptMethod method);
			// SendMessage(`message`).
			ScopedCall(ScriptSystem& system, uint32_t instanceId, std::string_view message);
			ScopedCall(ScriptSystem& system, uint32_t instanceId, CoroutineCall);
			~ScopedCall();

			ScopedCall(const ScopedCall&) = delete;
			ScopedCall& operator=(const ScopedCall&) = delete;
		private:
			ScriptSystem& m_System;
			uint32_t m_InstanceId;
			std::string_view m_Callback;
			int m_UncaughtExceptions = std::uncaught_exceptions();
			ProfileScope m_Scope;
			ProfileUserSampleFrame m_Samples;
		};
	private:
		// The profiler scope of a call (when the profiler records) and the instance's entity.
		ProfileScopeId GetCallScope(uint32_t instanceId, ScriptMethod method) const;
		ProfileScopeId GetMessageScope(uint32_t instanceId, std::string_view message) const;
		ProfileScopeId GetCoroutineScope(uint32_t instanceId) const;
		uint64_t GetCallContext(uint32_t instanceId) const;
		// Reports samples a call left open (once per script and sample).
		void ReportUnclosedSamples(uint32_t instanceId, std::string_view callback, uint32_t count, ProfileScopeId outermost);

		struct Instance
		{
			uint32_t Id = 0;
			entt::entity Handle = entt::null;
			UUID EntityID = 0;
			AssetHandle Script = 0;
			ScriptClass* Class = nullptr; // owned by m_Classes
			int SelfRef = -2;             // LUA_NOREF
			bool Enabled = true;          // ScriptComponent.Scripts[i].Enabled
			bool Active = false;          // the entity is active in the hierarchy (as last seen)
			bool Created = false;         // OnCreate ran (deferred until the entity is first active)
			bool EnableNotified = false;  // OnEnable ran; OnDisable is owed
			bool Started = false;
			bool Faulted = false;
			bool Destroying = false; // OnDisable/OnDestroy are running
			bool Destroyed = false;
			std::optional<ScriptError> LastError; // the error that faulted the instance
		};

		struct TimedDestroy
		{
			entt::entity Handle = entt::null;
			UUID EntityID = 0;
			double Time = 0.0;
		};

		bool EnsureContext();
		void ShutdownContext();
		ScriptClass* GetClass(AssetHandle script);
		void CreateInstancesFor(Entity entity);
		// Appends an instance record (its slot in component order) without running anything.
		uint32_t ReserveInstance(Entity entity, AssetHandle script, bool enabled);
		// Loads the class, builds self and activates the instance (runs scripts).
		void InitializeInstance(uint32_t id, const Value& overrides);
		bool BuildSelf(Instance& instance, const Value& overrides);
		void Activate(uint32_t instanceId);
		void DestroyInstance(uint32_t instanceId, bool notify);
		void DestroyInstancesOf(entt::entity handle);
		bool CanReceive(const Instance& instance, ScriptMethod method) const;
		void Dispatch(ScriptMethod method, float deltaTime);
		// Calls `method` on one instance (no arguments, or the delta time). Returns false if it faulted.
		bool Invoke(uint32_t instanceId, ScriptMethod method, std::optional<float> deltaTime = std::nullopt);
		void RunPendingStarts();
		void ProcessTimedDestroys();
		void CompactInstances();
		Instance* FindInstance(uint32_t instanceId);
		const Instance* FindInstance(uint32_t instanceId) const;
		Instance* FindInstanceByEntry(entt::entity handle, size_t scriptIndex);
		const Instance* FindInstanceByEntry(entt::entity handle, size_t scriptIndex) const;
	private:
		Scene& m_Scene;
		Ref<IScriptAssetProvider> m_Assets;
		Scope<ScriptPhysicsBridge> m_PhysicsBridge; // physics contacts -> Lua callbacks while running
		Scope<ScriptUIBridge> m_UIBridge;           // UI events -> Lua callbacks while running
		Scope<ScriptNetworkBridge> m_NetworkBridge; // network events -> Lua callbacks while running
		Scope<LuaContext> m_Context;
		Scope<LuaCoroutineScheduler> m_Coroutines;
		Scope<TweenRunner> m_Tweens;
		std::unordered_map<AssetHandle, Scope<ScriptClass>> m_Classes; // null entry: failed to load
		std::vector<Instance> m_Instances;                             // creation order
		std::unordered_map<uint32_t, size_t> m_InstanceIndex;          // id -> index in m_Instances
		std::unordered_map<entt::entity, std::vector<uint32_t>> m_EntityInstances; // component order
		std::vector<TimedDestroy> m_TimedDestroys;
		std::vector<ScriptDebugLine> m_DebugLines;
		// (script, sample) pairs whose unclosed Profiler.BeginSample was reported.
		std::unordered_set<uint64_t> m_ReportedUnclosedSamples;
		ScriptMaterials m_Materials;
		ScriptTime m_Time;
		int m_InstanceIdsRef = -2; // weak-keyed table: self -> instance id
		uint32_t m_NextInstanceId = 1;
		bool m_Running = false;
		bool m_ContextFailed = false;
		bool m_DebugLineWarningShown = false;
		bool m_NeedsCompaction = false;
	};

}
