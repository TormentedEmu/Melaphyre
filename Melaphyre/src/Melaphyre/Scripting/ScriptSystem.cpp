#include "mppch.h"
#include "ScriptSystem.h"

#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaCoroutineScheduler.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptClass.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptPhysicsBridge.h"
#include "Melaphyre/Scripting/TweenRunner.h"
#include "Melaphyre/Scripting/ScriptPrefs.h"
#include "Melaphyre/Scripting/ScriptNetworkBridge.h"
#include "Melaphyre/Scripting/ScriptUIBridge.h"
#include "Melaphyre/UI/UISystem.h"

#include <unordered_set>

namespace Melaphyre {

	namespace {

		constexpr size_t MaxDebugLines = 65536;

		constexpr std::string_view MethodNames[] = {
			"OnCreate", "OnStart", "OnUpdate", "OnFixedUpdate", "OnLateUpdate", "OnEnable", "OnDisable", "OnDestroy",
			"OnCollisionEnter", "OnCollisionStay", "OnCollisionExit", "OnTriggerEnter", "OnTriggerStay", "OnTriggerExit", "OnJointBreak"
		};
		static_assert(std::size(MethodNames) == static_cast<size_t>(ScriptMethod::Count));

		bool IsUpdateMethod(ScriptMethod method)
		{
			return method == ScriptMethod::OnUpdate || method == ScriptMethod::OnFixedUpdate || method == ScriptMethod::OnLateUpdate;
		}

		ScriptMethod CollisionMethod(ScriptContactPhase phase)
		{
			switch (phase)
			{
				case ScriptContactPhase::Enter: return ScriptMethod::OnCollisionEnter;
				case ScriptContactPhase::Stay: return ScriptMethod::OnCollisionStay;
				case ScriptContactPhase::Exit: return ScriptMethod::OnCollisionExit;
			}
			return ScriptMethod::OnCollisionEnter;
		}

		ScriptMethod TriggerMethod(ScriptContactPhase phase)
		{
			switch (phase)
			{
				case ScriptContactPhase::Enter: return ScriptMethod::OnTriggerEnter;
				case ScriptContactPhase::Stay: return ScriptMethod::OnTriggerStay;
				case ScriptContactPhase::Exit: return ScriptMethod::OnTriggerExit;
			}
			return ScriptMethod::OnTriggerEnter;
		}

		bool IsScriptComponent(const ComponentInfo& component)
		{
			return component.TypeID == entt::type_hash<ScriptComponent>::value();
		}

	}

	std::string_view ScriptMethodName(ScriptMethod method)
	{
		const size_t index = static_cast<size_t>(method);
		return index < std::size(MethodNames) ? MethodNames[index] : std::string_view("?");
	}

	ScriptSystem::ScriptSystem(Scene& scene)
		: m_Scene(scene), m_Assets(ScriptEngine::GetAssetProvider())
	{
	}

	ScriptSystem::~ScriptSystem()
	{
		ShutdownContext();
		if (m_Running)
			ScriptEngine::OnSystemStopped();
	}

	// --- Lifecycle ------------------------------------------------------------------------------

	void ScriptSystem::OnRuntimeStart()
	{
		MP_PROFILE_FUNCTION();

		m_Running = true;
		ScriptEngine::OnSystemStarted();
		// A state created before the scene ran (GetLuaContext) becomes debuggable now.
		if (m_Context)
			LuaDebugger::Get().Register(*m_Context);
		// Contacts reach the behaviours through the scene's physics, when the scene has one.
		if (PhysicsScene* physics = PhysicsScene::Get(m_Scene))
		{
			m_PhysicsBridge = CreateScope<ScriptPhysicsBridge>(*this);
			physics->AddContactHandler(*m_PhysicsBridge);
		}
		// UI events reach the behaviours and listeners through the scene's UI system (it starts first).
		if (UISystem* ui = UISystem::Get(m_Scene))
		{
			m_UIBridge = CreateScope<ScriptUIBridge>(*this);
			ui->AddEventHandler(*m_UIBridge);
		}
		// Network events likewise (the network system starts after the scripts, stops before them).
		if (NetworkSystem* network = NetworkSystem::Get(m_Scene))
		{
			m_NetworkBridge = CreateScope<ScriptNetworkBridge>(*this);
			network->AddEventHandler(*m_NetworkBridge);
		}
		m_Time = ScriptTime();
		m_Time.FixedDeltaTime = m_Scene.GetFixedTimestep();
		m_Time.FrameCount = m_Scene.GetFrameCount();
		try
		{
			// Instances are created in hierarchy order (parents first, siblings in order), then in
			// component order: a deterministic creation and dispatch order.
			for (Entity entity : m_Scene.GetEntitiesInHierarchyOrder())
			{
				if (entity.HasComponent<ScriptComponent>())
					CreateInstancesFor(entity);
			}
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	void ScriptSystem::OnRuntimeStop()
	{
		MP_PROFILE_FUNCTION();

		if (m_PhysicsBridge)
		{
			if (PhysicsScene* physics = PhysicsScene::Get(m_Scene))
				physics->RemoveContactHandler(*m_PhysicsBridge);
			m_PhysicsBridge.reset();
		}
		// No UI events from here on; the bridge itself stays until the Lua state is gone, because OnDestroy
		// may still remove its listeners.
		if (m_UIBridge)
		{
			if (UISystem* ui = UISystem::Get(m_Scene))
				ui->RemoveEventHandler(*m_UIBridge);
		}
		if (m_NetworkBridge)
		{
			if (NetworkSystem* network = NetworkSystem::Get(m_Scene))
				network->RemoveEventHandler(*m_NetworkBridge);
			m_NetworkBridge.reset();
		}

		try
		{
			// OnDisable and OnDestroy in reverse creation order. Instances created by those callbacks
			// are dropped without callbacks.
			for (size_t i = m_Instances.size(); i > 0; i--)
				DestroyInstance(m_Instances[i - 1].Id, true);
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
		ShutdownContext();
		m_UIBridge.reset();
		// After the last script ran (OnDestroy may still use its materials).
		m_Materials.RemoveAll();

		if (ScriptEngine::GetPrefs().IsDirty())
		{
			if (Result<void> saved = ScriptEngine::GetPrefs().Save(); saved.IsError())
				MP_CORE_ERROR("Prefs could not be saved: {}", saved.GetError());
		}
		if (m_Running)
			ScriptEngine::OnSystemStopped();
		m_Running = false;
	}

	void ScriptSystem::OnBeginFrame(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		// Lua's clock: the scene's, which keeps unscaled time running while the time scale is 0.
		const float unscaled = m_Scene.GetLastUnscaledDeltaTime();
		m_Time.DeltaTime = timestep.GetSeconds();
		m_Time.UnscaledDeltaTime = unscaled;
		m_Time.UnscaledTime = m_Scene.GetUnscaledTime();
		m_Time.Time = m_Scene.GetTime();
		m_Time.FixedDeltaTime = m_Scene.GetFixedTimestep();
		m_Time.FrameCount = m_Scene.GetFrameCount();

		// Debug lines live until the frame after their duration ran out.
		std::erase_if(m_DebugLines, [](const ScriptDebugLine& line) { return line.RemainingTime <= 0.0f; });
		for (ScriptDebugLine& line : m_DebugLines)
			line.RemainingTime -= unscaled;

		if (m_ContextFailed)
			return;
		try
		{
			ProcessTimedDestroys();
			RefreshActivation();
			RunPendingStarts();
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	void ScriptSystem::OnFixedUpdate(Timestep fixedTimestep)
	{
		m_Time.InFixedUpdate = true;
		try
		{
			Dispatch(ScriptMethod::OnFixedUpdate, fixedTimestep.GetSeconds());
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
		m_Time.InFixedUpdate = false;
	}

	void ScriptSystem::OnUpdate(Timestep timestep)
	{
		try
		{
			Dispatch(ScriptMethod::OnUpdate, timestep.GetSeconds());
			if (m_Coroutines)
				m_Coroutines->ResumeAll(m_Time);
			if (m_Tweens)
				m_Tweens->Update(m_Time);
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	void ScriptSystem::OnLateUpdate(Timestep timestep)
	{
		try
		{
			Dispatch(ScriptMethod::OnLateUpdate, timestep.GetSeconds());
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	void ScriptSystem::OnPostUpdate([[maybe_unused]] Timestep timestep)
	{
		if (m_NeedsCompaction)
			CompactInstances();
	}

	void ScriptSystem::OnEntityDestroyed(Entity entity)
	{
		try
		{
			DestroyInstancesOf(entity.GetHandle());
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
		if (m_UIBridge)
			m_UIBridge->OnEntityDestroyed(entity.GetHandle());

		// Remember the name in the entity's userdata for "destroyed entity" errors.
		if (m_Context)
		{
			lua_State* L = m_Context->GetState();
			lua_rawgeti(L, LUA_REGISTRYINDEX, m_Context->GetEntityCacheRef());
			if (lua_rawgeti(L, -1, static_cast<lua_Integer>(entt::to_integral(entity.GetHandle()))) == LUA_TUSERDATA)
			{
				if (ScriptEntity* scriptEntity = ToScriptEntity(L, -1))
					scriptEntity->DestroyedName = entity.GetName();
			}
			lua_pop(L, 2);
		}
		std::erase_if(m_TimedDestroys, [&](const TimedDestroy& destroy) { return destroy.Handle == entity.GetHandle(); });
	}

	void ScriptSystem::OnComponentAdded(Entity entity, const ComponentInfo& component)
	{
		if (!m_Running || !IsScriptComponent(component))
			return;
		try
		{
			CreateInstancesFor(entity);
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	void ScriptSystem::OnComponentRemoved(Entity entity, const ComponentInfo& component)
	{
		if (!m_Running || !IsScriptComponent(component))
			return;
		try
		{
			DestroyInstancesOf(entity.GetHandle());
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	// --- Context and classes --------------------------------------------------------------------

	bool ScriptSystem::EnsureContext()
	{
		if (m_Context)
			return true;
		if (m_ContextFailed)
			return false;

		LuaContextSpecification specification;
		specification.Kind = LuaContextKind::Runtime;
		specification.Name = m_Scene.GetName();
		specification.TargetScene = &m_Scene;
		specification.System = this;
		specification.Assets = m_Assets;
		specification.Settings = ScriptEngine::GetSettings();
		specification.BindingModules = ScriptEngine::GetBindingModules();
		Result<Scope<LuaContext>> context = LuaContext::Create(specification);
		if (context.IsError())
		{
			MP_CORE_ERROR("Scene '{}': scripts cannot run: {}", m_Scene.GetName(), context.GetError());
			m_ContextFailed = true;
			return false;
		}
		m_Context = std::move(context).GetValue();

		ScriptError error;
		const bool created = m_Context->ProtectedInvoke([this](lua_State* L) -> int {
			// self -> instance id; weak keys so dropped instances can be collected.
			lua_createtable(L, 0, 16);
			lua_createtable(L, 0, 1);
			lua_pushliteral(L, "k");
			lua_setfield(L, -2, "__mode");
			lua_setmetatable(L, -2);
			m_InstanceIdsRef = luaL_ref(L, LUA_REGISTRYINDEX);
			return 0;
		}, error);
		if (!created)
		{
			MP_CORE_ERROR("Scene '{}': scripts cannot run: {}", m_Scene.GetName(), error.ToString());
			m_Context.reset();
			m_ContextFailed = true;
			return false;
		}
		m_Coroutines = CreateScope<LuaCoroutineScheduler>(*this, *m_Context);
		m_Tweens = CreateScope<TweenRunner>(*m_Context);
		// Only playing scenes are debugged (not the editor's edit-mode console state).
		if (m_Running)
			LuaDebugger::Get().Register(*m_Context);
		return true;
	}

	void ScriptSystem::ShutdownContext()
	{
		// References into the state are released before it is closed. Coroutines are stopped while the
		// scheduler is still reachable: closing them may run script code.
		if (m_Coroutines)
			m_Coroutines->StopEverything();
		m_Coroutines.reset();
		m_Tweens.reset();
		m_Classes.clear();
		m_Instances.clear();
		m_InstanceIndex.clear();
		m_EntityInstances.clear();
		m_TimedDestroys.clear();
		m_InstanceIdsRef = LUA_NOREF;
		if (m_UIBridge)
			m_UIBridge->RemoveAllListeners();
		m_Context.reset();
	}

	ScriptClass* ScriptSystem::GetClass(AssetHandle script)
	{
		if (auto it = m_Classes.find(script); it != m_Classes.end())
			return it->second.get();
		if (!EnsureContext())
			return nullptr;

		// A failure is remembered (null), so it is reported once per class, not per instance. The entry
		// also stops a script whose top level adds itself from recursing.
		m_Classes.emplace(script, nullptr);
		if (!m_Assets)
		{
			MP_CORE_ERROR("Scene '{}': script {} cannot be loaded: no script asset provider is set", m_Scene.GetName(), script);
			return nullptr;
		}
		std::optional<ScriptSource> source = m_Assets->LoadScript(script);
		if (!source)
		{
			MP_CORE_ERROR("Scene '{}': script asset {} was not found", m_Scene.GetName(), script);
			return nullptr;
		}
		ScriptError error;
		Scope<ScriptClass> scriptClass = ScriptClass::Load(*m_Context, *source, error);
		if (!scriptClass)
		{
			MP_CORE_ERROR("Script '{}' failed to load: {}{}{}", source->Path, error.ToString(), error.Traceback.empty() ? "" : "\n", error.Traceback);
			return nullptr;
		}
		for (const std::string& warning : scriptClass->GetWarnings())
			MP_CORE_WARN("{}: {}", source->Path, warning);
		ScriptClass* loaded = scriptClass.get();
		m_Classes[script] = std::move(scriptClass);
		return loaded;
	}

	// --- Instances ------------------------------------------------------------------------------

	void ScriptSystem::CreateInstancesFor(Entity entity)
	{
		const ScriptComponent* component = entity.TryGetComponent<ScriptComponent>();
		if (!component || m_EntityInstances.contains(entity.GetHandle()))
			return;
		// A copy: creating instances runs scripts, which may add components (the pool may move).
		const std::vector<ScriptEntry> entries = component->Scripts;
		// Every entry gets its slot before any script runs, so instance i stays Scripts[i] even when an
		// OnCreate adds a script to the same entity.
		m_EntityInstances[entity.GetHandle()];
		std::vector<uint32_t> ids;
		ids.reserve(entries.size());
		for (const ScriptEntry& entry : entries)
			ids.push_back(ReserveInstance(entity, entry.Script, entry.Enabled));
		for (size_t i = 0; i < entries.size(); i++)
		{
			if (!m_Scene.IsValid(entity))
				return;
			InitializeInstance(ids[i], entries[i].Properties);
		}
	}

	uint32_t ScriptSystem::ReserveInstance(Entity entity, AssetHandle script, bool enabled)
	{
		Instance instance;
		instance.Id = m_NextInstanceId++;
		instance.Handle = entity.GetHandle();
		instance.EntityID = entity.GetUUID();
		instance.Script = script;
		instance.Enabled = enabled;
		const uint32_t id = instance.Id;
		m_InstanceIndex.emplace(id, m_Instances.size());
		m_Instances.push_back(std::move(instance));
		m_EntityInstances[entity.GetHandle()].push_back(id);
		return id;
	}

	void ScriptSystem::InitializeInstance(uint32_t id, const Value& overrides)
	{
		const Instance* reserved = FindInstance(id);
		if (!reserved || reserved->Destroyed || reserved->Destroying)
			return;
		const AssetHandle script = reserved->Script;
		ScriptClass* scriptClass = m_ContextFailed ? nullptr : GetClass(script);
		// Loading the class may have run scripts: look the instance up again.
		Instance* instance = FindInstance(id);
		if (!instance || instance->Destroyed || instance->Destroying)
			return;
		if (!scriptClass)
		{
			// The entry keeps its slot (component order) but never runs.
			instance->Destroyed = true;
			m_NeedsCompaction = true;
			return;
		}
		instance->Class = scriptClass;
		if (!BuildSelf(*instance, overrides))
			return;
		if (Instance* built = FindInstance(id))
		{
			Entity entity(built->Handle, &m_Scene);
			built->Active = m_Scene.IsValid(entity) && m_Scene.IsActiveInHierarchy(entity);
			if (built->Active)
				Activate(id);
		}
	}

	bool ScriptSystem::BuildSelf(Instance& target, const Value& overrides)
	{
		const uint32_t id = target.Id;
		const entt::entity handle = target.Handle;
		const UUID entityID = target.EntityID;
		ScriptClass& scriptClass = *target.Class;
		const ScriptPropertySchema& schema = scriptClass.GetSchema();
		const std::string context = DescribeInstance(id, "properties");

		// Overrides first: warnings are reported once per instance, values pushed below.
		std::vector<Value> values;
		values.reserve(schema.Properties.size());
		for (const ScriptPropertyInfo& property : schema.Properties)
		{
			const Value* stored = overrides.GetType() == ValueType::Map ? overrides.Find(property.Name) : nullptr;
			if (!stored)
			{
				values.push_back(property.Default);
				continue;
			}
			Result<Value> coerced = ScriptPropertySchema::CoerceOverride(property, *stored);
			if (coerced.IsError())
			{
				MP_CORE_WARN("{}: {}; using the default", context, coerced.GetError());
				values.push_back(property.Default);
				continue;
			}
			values.push_back(std::move(coerced).GetValue());
		}
		if (overrides.GetType() == ValueType::Map)
		{
			for (const auto& [name, value] : overrides.GetMap())
			{
				if (!schema.Find(name))
					MP_CORE_WARN("{}: property '{}' is not declared by the script; ignored", context, name);
			}
		}

		int selfRef = LUA_NOREF;
		ScriptError error;
		const bool built = m_Context->ProtectedInvoke([&](lua_State* L) -> int {
			lua_createtable(L, 0, static_cast<int>(schema.Properties.size()) + 2);
			const int self = lua_gettop(L);
			lua_rawgeti(L, LUA_REGISTRYINDEX, scriptClass.GetInstanceMetatableRef());
			lua_setmetatable(L, self);
			lua_pushliteral(L, "entity");
			PushEntity(L, handle);
			lua_rawset(L, self);
			lua_pushliteral(L, "transform");
			sol::stack::push(L, ScriptTransform{ handle, entityID });
			lua_rawset(L, self);
			// Every value is pushed fresh: instances never share vectors or arrays.
			for (size_t i = 0; i < schema.Properties.size(); i++)
			{
				const ScriptPropertyInfo& property = schema.Properties[i];
				lua_pushlstring(L, property.Name.data(), property.Name.size());
				LuaValue::Push(L, values[i], LuaValueType::Of(property));
				lua_rawset(L, self);
			}
			lua_rawgeti(L, LUA_REGISTRYINDEX, m_InstanceIdsRef);
			lua_pushvalue(L, self);
			lua_pushinteger(L, static_cast<lua_Integer>(id));
			lua_rawset(L, -3);
			lua_pop(L, 1);
			selfRef = luaL_ref(L, LUA_REGISTRYINDEX);
			return 0;
		}, error);

		Instance* instance = FindInstance(id);
		if (!built || !instance)
		{
			if (instance)
			{
				instance->Destroyed = true;
				m_NeedsCompaction = true;
			}
			error.Context = context;
			MP_CORE_ERROR("{}", error.ToString());
			return false;
		}
		instance->SelfRef = selfRef;
		return true;
	}

	void ScriptSystem::Activate(uint32_t instanceId)
	{
		Instance* instance = FindInstance(instanceId);
		if (!instance || instance->Destroyed || instance->Destroying || instance->Faulted)
			return;
		if (!instance->Created)
		{
			instance->Created = true;
			if (!Invoke(instanceId, ScriptMethod::OnCreate))
				return;
			instance = FindInstance(instanceId);
		}
		// OnCreate may have disabled the instance, deactivated or destroyed its entity.
		if (instance && !instance->Destroyed && !instance->Destroying && !instance->Faulted && instance->Enabled && instance->Active && !instance->EnableNotified)
		{
			instance->EnableNotified = true;
			Invoke(instanceId, ScriptMethod::OnEnable);
		}
	}

	void ScriptSystem::DestroyInstance(uint32_t instanceId, bool notify)
	{
		Instance* instance = FindInstance(instanceId);
		// Destroying: OnDisable/OnDestroy are running and may destroy the entity or remove the Script
		// component again; each instance is destroyed once.
		if (!instance || instance->Destroyed || instance->Destroying)
			return;
		instance->Destroying = true;
		// Closing coroutines may run script code (to-be-closed variables): look the instance up again.
		if (m_Coroutines)
			m_Coroutines->StopAll(instanceId);
		instance = FindInstance(instanceId);
		if (!instance)
			return;
		if (notify && instance->Created && !instance->Faulted)
		{
			const bool owesDisable = instance->EnableNotified;
			instance->EnableNotified = false;
			if (owesDisable)
				Invoke(instanceId, ScriptMethod::OnDisable);
			instance = FindInstance(instanceId);
			if (instance && !instance->Faulted)
				Invoke(instanceId, ScriptMethod::OnDestroy);
			instance = FindInstance(instanceId);
			if (!instance)
				return;
		}
		instance->Destroyed = true;
		if (m_Context && instance->SelfRef != LUA_NOREF)
			luaL_unref(m_Context->GetState(), LUA_REGISTRYINDEX, instance->SelfRef);
		instance->SelfRef = LUA_NOREF;
		m_NeedsCompaction = true;
		// Coroutines started by OnDisable/OnDestroy.
		if (m_Coroutines)
			m_Coroutines->StopAll(instanceId);
	}

	void ScriptSystem::DestroyInstancesOf(entt::entity handle)
	{
		// By position in the live list: scripts added to the entity by OnDisable/OnDestroy are
		// destroyed too.
		for (size_t i = 0;; i++)
		{
			auto it = m_EntityInstances.find(handle);
			if (it == m_EntityInstances.end() || i >= it->second.size())
				break;
			DestroyInstance(it->second[i], true);
		}
		m_EntityInstances.erase(handle);
	}

	bool ScriptSystem::CanReceive(const Instance& instance, ScriptMethod method) const
	{
		if (!instance.Created || instance.Faulted || instance.Destroyed || instance.Destroying || !instance.Enabled || !instance.Active || !instance.Class)
			return false;
		if (!instance.Class->Implements(method) || (IsUpdateMethod(method) && !instance.Started))
			return false;
		const Entity entity(instance.Handle, &m_Scene);
		return m_Scene.IsValid(entity) && !m_Scene.IsPendingDestroy(entity);
	}

	void ScriptSystem::Dispatch(ScriptMethod method, float deltaTime)
	{
		MP_PROFILE_FUNCTION();

		if (!m_Context)
			return;
		// Instances created during this dispatch join at the next phase.
		const size_t count = m_Instances.size();
		for (size_t i = 0; i < count && i < m_Instances.size(); i++)
		{
			if (CanReceive(m_Instances[i], method))
				Invoke(m_Instances[i].Id, method, deltaTime);
		}
	}

	bool ScriptSystem::Invoke(uint32_t instanceId, ScriptMethod method, std::optional<float> deltaTime)
	{
		const Instance* instance = FindInstance(instanceId);
		if (!instance || !instance->Class || !m_Context || !instance->Class->Implements(method))
			return true;

		lua_State* L = m_Context->GetState();
		if (!lua_checkstack(L, 4))
		{
			Fault(instanceId, ScriptMethodName(method), ScriptError{ "the Lua stack is exhausted" });
			return false;
		}
		const ScopedCall call(*this, instanceId, method);
		// No allocation on this path: registry references and a number.
		lua_rawgeti(L, LUA_REGISTRYINDEX, instance->Class->GetMethodRef(method));
		lua_rawgeti(L, LUA_REGISTRYINDEX, instance->SelfRef);
		int argumentCount = 1;
		if (deltaTime)
		{
			lua_pushnumber(L, static_cast<lua_Number>(*deltaTime));
			argumentCount++;
		}
		ScriptError error;
		if (!m_Context->ProtectedCall(argumentCount, 0, error))
		{
			Fault(instanceId, ScriptMethodName(method), std::move(error));
			return false;
		}
		return true;
	}

	void ScriptSystem::RunPendingStarts()
	{
		// Instances created by OnStart calls are started in the same pass (the size grows).
		for (size_t i = 0; i < m_Instances.size(); i++)
		{
			Instance& instance = m_Instances[i];
			if (instance.Started || !instance.Created || instance.Faulted || instance.Destroyed || instance.Destroying || !instance.Enabled || !instance.Active)
				continue;
			if (m_Scene.IsPendingDestroy(Entity(instance.Handle, &m_Scene)))
				continue;
			instance.Started = true;
			Invoke(instance.Id, ScriptMethod::OnStart);
		}
	}

	void ScriptSystem::RefreshActivation()
	{
		if (!m_Context)
			return;
		for (size_t i = 0; i < m_Instances.size(); i++)
		{
			Instance& instance = m_Instances[i];
			if (instance.Destroyed || instance.Destroying || instance.Faulted || !instance.Class)
				continue;
			Entity entity(instance.Handle, &m_Scene);
			if (!m_Scene.IsValid(entity))
				continue;
			const bool active = m_Scene.IsActiveInHierarchy(entity);
			if (active == instance.Active)
				continue;
			instance.Active = active;
			const uint32_t id = instance.Id;
			if (active)
			{
				Activate(id);
				continue;
			}
			// Deactivation stops coroutines (Unity semantics; closing them may run script code, so the
			// instance is looked up again) and calls OnDisable.
			if (m_Coroutines)
				m_Coroutines->StopAll(id);
			Instance* current = FindInstance(id);
			if (current && current->EnableNotified)
			{
				current->EnableNotified = false;
				Invoke(id, ScriptMethod::OnDisable);
			}
		}
	}

	void ScriptSystem::ProcessTimedDestroys()
	{
		if (m_TimedDestroys.empty())
			return;
		std::vector<TimedDestroy> due;
		std::vector<TimedDestroy> pending;
		for (const TimedDestroy& destroy : m_TimedDestroys)
			(destroy.Time <= m_Time.Time ? due : pending).push_back(destroy);
		m_TimedDestroys = std::move(pending);
		for (const TimedDestroy& destroy : due)
		{
			if (Entity entity = m_Scene.GetEntityByUUID(destroy.EntityID))
				m_Scene.DestroyEntity(entity);
		}
	}

	void ScriptSystem::CompactInstances()
	{
		std::erase_if(m_Instances, [](const Instance& instance) { return instance.Destroyed; });
		m_InstanceIndex.clear();
		for (size_t i = 0; i < m_Instances.size(); i++)
			m_InstanceIndex.emplace(m_Instances[i].Id, i);
		m_NeedsCompaction = false;
	}

	ScriptSystem::Instance* ScriptSystem::FindInstance(uint32_t instanceId)
	{
		auto it = m_InstanceIndex.find(instanceId);
		return it != m_InstanceIndex.end() ? &m_Instances[it->second] : nullptr;
	}

	const ScriptSystem::Instance* ScriptSystem::FindInstance(uint32_t instanceId) const
	{
		auto it = m_InstanceIndex.find(instanceId);
		return it != m_InstanceIndex.end() ? &m_Instances[it->second] : nullptr;
	}

	ScriptSystem::Instance* ScriptSystem::FindInstanceByEntry(entt::entity handle, size_t scriptIndex)
	{
		auto it = m_EntityInstances.find(handle);
		if (it == m_EntityInstances.end() || scriptIndex >= it->second.size())
			return nullptr;
		return FindInstance(it->second[scriptIndex]);
	}

	const ScriptSystem::Instance* ScriptSystem::FindInstanceByEntry(entt::entity handle, size_t scriptIndex) const
	{
		auto it = m_EntityInstances.find(handle);
		if (it == m_EntityInstances.end() || scriptIndex >= it->second.size())
			return nullptr;
		return FindInstance(it->second[scriptIndex]);
	}

	void ScriptSystem::Fault(uint32_t instanceId, std::string_view what, ScriptError error)
	{
		Instance* instance = FindInstance(instanceId);
		if (!instance || instance->Faulted)
			return;
		// The debugger ended or refused the call: not the script's fault.
		if (error.Aborted)
			return;
		if (error.Context.empty())
			error.Context = DescribeInstance(instanceId, what);
		MP_CORE_ERROR("{}{}{}", error.ToString(), error.Traceback.empty() ? "" : "\n", error.Traceback);
		ScriptEngine::OnInstanceFaulted();
		instance->Faulted = true;
		instance->LastError = std::move(error);
		if (m_Coroutines)
			m_Coroutines->StopAll(instanceId);
	}

	ScriptSystem::ScopedCall::ScopedCall(ScriptSystem& system, uint32_t instanceId, ScriptMethod method)
		: m_System(system), m_InstanceId(instanceId), m_Callback(ScriptMethodName(method)), m_Scope(Profiler::IsEnabled() ? system.GetCallScope(instanceId, method) : FrameScopeId, Profiler::IsEnabled() ? system.GetCallContext(instanceId) : 0)
	{
	}

	ScriptSystem::ScopedCall::ScopedCall(ScriptSystem& system, uint32_t instanceId, std::string_view message)
		: m_System(system), m_InstanceId(instanceId), m_Callback(message), m_Scope(Profiler::IsEnabled() ? system.GetMessageScope(instanceId, message) : FrameScopeId, Profiler::IsEnabled() ? system.GetCallContext(instanceId) : 0)
	{
	}

	ScriptSystem::ScopedCall::ScopedCall(ScriptSystem& system, uint32_t instanceId, CoroutineCall)
		: m_System(system), m_InstanceId(instanceId), m_Callback("a coroutine"), m_Scope(Profiler::IsEnabled() ? system.GetCoroutineScope(instanceId) : FrameScopeId, Profiler::IsEnabled() ? system.GetCallContext(instanceId) : 0)
	{
	}

	ScriptSystem::ScopedCall::~ScopedCall()
	{
		ProfileScopeId outermost = 0;
		const uint32_t unclosed = m_Samples.Leave(&outermost);
		// While a Lua error unwinds the call, the error is what gets reported (the instance faults); a
		// destructor must not log (and possibly throw) then.
		if (unclosed > 0 && std::uncaught_exceptions() == m_UncaughtExceptions)
			m_System.ReportUnclosedSamples(m_InstanceId, m_Callback, unclosed, outermost);
	}

	ProfileScopeId ScriptSystem::GetCallScope(uint32_t instanceId, ScriptMethod method) const
	{
		const Instance* instance = FindInstance(instanceId);
		return instance && instance->Class ? instance->Class->GetProfileScope(method) : FrameScopeId;
	}

	ProfileScopeId ScriptSystem::GetMessageScope(uint32_t instanceId, std::string_view message) const
	{
		const Instance* instance = FindInstance(instanceId);
		return instance && instance->Class ? instance->Class->GetMessageProfileScope(message) : FrameScopeId;
	}

	ProfileScopeId ScriptSystem::GetCoroutineScope(uint32_t instanceId) const
	{
		const Instance* instance = FindInstance(instanceId);
		return instance && instance->Class ? instance->Class->GetCoroutineProfileScope() : FrameScopeId;
	}

	uint64_t ScriptSystem::GetCallContext(uint32_t instanceId) const
	{
		const Instance* instance = FindInstance(instanceId);
		return instance ? static_cast<uint64_t>(instance->EntityID) : 0;
	}

	void ScriptSystem::ReportUnclosedSamples(uint32_t instanceId, std::string_view callback, uint32_t count, ProfileScopeId outermost)
	{
		const Instance* instance = FindInstance(instanceId);
		const AssetHandle script = instance ? instance->Script : AssetHandle(0);
		// One report per script and sample name: a callback that forgets EndSample does so every frame.
		const uint64_t key = (static_cast<uint64_t>(script) * 1099511628211ull) ^ outermost;
		if (!m_ReportedUnclosedSamples.insert(key).second)
			return;
		MP_CORE_WARN("Profiler.BeginSample('{}') in {} was not ended before the callback returned; {} open sample(s) were ended there (end every sample in the callback that began it)",
			Profiler::GetScopeInfo(outermost).Name, DescribeInstance(instanceId, callback), count);
	}

	std::string ScriptSystem::DescribeInstance(uint32_t instanceId, std::string_view what) const
	{
		const Instance* instance = FindInstance(instanceId);
		if (!instance)
			return fmt::format("script instance {}", instanceId);
		const std::string className = instance->Class ? instance->Class->GetName() : fmt::format("script {}", instance->Script);
		Entity entity = m_Scene.GetEntityByUUID(instance->EntityID);
		const std::string entityName = entity ? entity.GetName() : std::string("<destroyed>");
		return fmt::format("{}:{} on entity '{}' ({})", className, what, entityName, instance->EntityID);
	}

	bool ScriptSystem::IsRunningScripts() const
	{
		return m_Context && m_Context->GetBudget().GetDepth() > 0;
	}

	std::optional<ScriptInstanceInfo> ScriptSystem::GetInstanceInfo(uint32_t instanceId) const
	{
		const Instance* instance = FindInstance(instanceId);
		if (!instance)
			return std::nullopt;
		ScriptInstanceInfo info;
		if (instance->Class)
		{
			info.ClassName = instance->Class->GetName();
			info.ScriptPath = instance->Class->GetPath();
		}
		Entity entity = m_Scene.GetEntityByUUID(instance->EntityID);
		info.EntityName = entity ? entity.GetName() : std::string("<destroyed>");
		info.EntityID = instance->EntityID;
		return info;
	}

	void ScriptSystem::HandlePanic(const std::exception& exception)
	{
		MP_CORE_CRITICAL("Scene '{}': scripting stopped after an unrecoverable Lua error: {}", m_Scene.GetName(), exception.what());
		m_ContextFailed = true;
		ShutdownContext();
	}

	// --- Binding services -----------------------------------------------------------------------

	void ScriptSystem::PushScript(lua_State* L, entt::entity entity, std::string_view name)
	{
		if (auto it = m_EntityInstances.find(entity); it != m_EntityInstances.end())
		{
			for (uint32_t id : it->second)
			{
				const Instance* instance = FindInstance(id);
				if (!instance || instance->Destroyed || !instance->Class || instance->SelfRef == LUA_NOREF)
					continue;
				if (instance->Class->GetName() == name || instance->Class->GetPath() == name)
				{
					lua_rawgeti(L, LUA_REGISTRYINDEX, instance->SelfRef);
					return;
				}
			}
		}
		lua_pushnil(L);
	}

	void ScriptSystem::AddScript(lua_State* L, entt::entity handle, AssetHandle script, int propertiesIndex)
	{
		Entity entity(handle, &m_Scene);
		ScriptClass* scriptClass = GetClass(script);
		if (!scriptClass)
			ScriptRaise(L, "AddScript: script {} could not be loaded (see the log)", script);

		Value overrides = Value::Map();
		if (propertiesIndex != 0)
		{
			lua_pushnil(L);
			while (lua_next(L, propertiesIndex))
			{
				if (lua_type(L, -2) != LUA_TSTRING)
					ScriptRaise(L, "AddScript: property names must be strings (got {})", LuaTypeName(L, -2));
				const std::string name(LuaStringView(L, -2));
				const ScriptPropertyInfo* property = scriptClass->GetSchema().Find(name);
				if (!property)
					ScriptRaise(L, "AddScript: {} declares no property '{}'", scriptClass->GetName(), name);
				Result<Value> value = LuaValue::ToValue(L, -1, LuaValueType::Of(*property));
				if (value.IsError())
					ScriptRaise(L, "AddScript: {}.{}: {}", scriptClass->GetName(), name, value.GetError());
				if (Result<void> applied = scriptClass->GetSchema().ApplyOverride(overrides, name, *value); applied.IsError())
					ScriptRaise(L, "AddScript: {}: {}", scriptClass->GetName(), applied.GetError());
				lua_pop(L, 1);
			}
		}

		if (!entity.HasComponent<ScriptComponent>())
			entity.AddComponent<ScriptComponent>();
		if (!m_Scene.IsValid(entity))
			ScriptRaise(L, "AddScript: the entity was destroyed while adding the script");
		entity.GetComponent<ScriptComponent>().Scripts.push_back(ScriptEntry{ script, true, overrides });
		const uint32_t id = ReserveInstance(entity, script, true);
		InitializeInstance(id, overrides);
		const Instance* instance = FindInstance(id);
		if (instance && instance->SelfRef != LUA_NOREF && !instance->Destroyed)
			lua_rawgeti(L, LUA_REGISTRYINDEX, instance->SelfRef);
		else
			lua_pushnil(L);
	}

	void ScriptSystem::SendMessage(lua_State* L, entt::entity entity, std::string_view method, int argumentCount)
	{
		auto it = m_EntityInstances.find(entity);
		if (it == m_EntityInstances.end())
			return;
		const std::vector<uint32_t> ids = it->second;
		const int firstArgument = lua_gettop(L) - argumentCount + 1;
		const std::string methodName(method);
		for (uint32_t id : ids)
		{
			const Instance* instance = FindInstance(id);
			if (!instance || !instance->Created || instance->Faulted || instance->Destroyed || !instance->Enabled || !instance->Active)
				continue;
			const int selfRef = instance->SelfRef;
			luaL_checkstack(L, argumentCount + 2, "SendMessage");
			for (int i = 0; i < argumentCount; i++)
				lua_pushvalue(L, firstArgument + i);
			ScriptError error;
			// On the caller's thread: the arguments are on its stack.
			const bool sent = m_Context->ProtectedInvokeOn(L, [this, id, selfRef, &methodName](lua_State* S) -> int {
				const int arguments = lua_gettop(S);
				lua_rawgeti(S, LUA_REGISTRYINDEX, selfRef);
				if (lua_getfield(S, -1, methodName.c_str()) != LUA_TFUNCTION)
					return 0;
				lua_insert(S, 1); // the method first
				lua_insert(S, 2); // then self, then the arguments
				const ScopedCall call(*this, id, std::string_view(methodName));
				lua_call(S, arguments + 1, 0);
				return 0;
			}, error, 0, 0, argumentCount);
			if (!sent)
				Fault(id, fmt::format("SendMessage('{}')", method), std::move(error));
		}
	}

	void ScriptSystem::BroadcastMessage(lua_State* L, std::string_view method, int argumentCount)
	{
		// The receivers first, in creation order: they may create or destroy behaviours while it travels.
		std::vector<entt::entity> receivers;
		std::unordered_set<entt::entity> seen;
		for (const Instance& instance : m_Instances)
		{
			if (instance.Created && !instance.Faulted && !instance.Destroyed && instance.Enabled && instance.Active && seen.insert(instance.Handle).second)
				receivers.push_back(instance.Handle);
		}
		for (entt::entity entity : receivers)
			SendMessage(L, entity, method, argumentCount);
	}

	void ScriptSystem::DestroyAfter(entt::entity handle, double delay)
	{
		Entity entity(handle, &m_Scene);
		if (!m_Scene.IsValid(entity))
			return;
		if (delay <= 0.0)
		{
			m_Scene.DestroyEntity(entity);
			return;
		}
		m_TimedDestroys.push_back(TimedDestroy{ handle, entity.GetUUID(), m_Time.Time + delay });
	}

	uint32_t ScriptSystem::FindInstanceId(lua_State* L, int selfIndex) const
	{
		if (lua_type(L, selfIndex) != LUA_TTABLE || m_InstanceIdsRef == LUA_NOREF)
			return 0;
		selfIndex = lua_absindex(L, selfIndex);
		lua_rawgeti(L, LUA_REGISTRYINDEX, m_InstanceIdsRef);
		lua_pushvalue(L, selfIndex);
		lua_rawget(L, -2);
		const uint32_t id = lua_isinteger(L, -1) ? static_cast<uint32_t>(lua_tointeger(L, -1)) : 0;
		lua_pop(L, 2);
		return id;
	}

	bool ScriptSystem::IsInstanceAlive(uint32_t instanceId) const
	{
		const Instance* instance = FindInstance(instanceId);
		return instance && !instance->Destroyed && !instance->Faulted;
	}

	bool ScriptSystem::IsInstanceEnabled(uint32_t instanceId) const
	{
		const Instance* instance = FindInstance(instanceId);
		return instance && instance->Enabled;
	}

	void ScriptSystem::SetInstanceEnabled(uint32_t instanceId, bool enabled)
	{
		Instance* instance = FindInstance(instanceId);
		if (!instance || instance->Destroyed || instance->Destroying || instance->Enabled == enabled)
			return;
		instance->Enabled = enabled;

		// The serialized flag follows (Unity's behaviour.enabled).
		if (auto list = m_EntityInstances.find(instance->Handle); list != m_EntityInstances.end())
		{
			const auto position = std::find(list->second.begin(), list->second.end(), instanceId);
			ScriptComponent* component = Entity(instance->Handle, &m_Scene).TryGetComponent<ScriptComponent>();
			const size_t index = static_cast<size_t>(position - list->second.begin());
			if (component && position != list->second.end() && index < component->Scripts.size())
				component->Scripts[index].Enabled = enabled;
		}

		if (!instance->Created || instance->Faulted)
			return;
		if (!enabled && instance->EnableNotified)
		{
			instance->EnableNotified = false;
			Invoke(instanceId, ScriptMethod::OnDisable);
		}
		else if (enabled && instance->Active && !instance->EnableNotified)
		{
			instance->EnableNotified = true;
			Invoke(instanceId, ScriptMethod::OnEnable);
		}
	}

	// --- Integration ----------------------------------------------------------------------------

	void ScriptSystem::DispatchCollision(const ScriptCollision& collision)
	{
		const ScriptMethod method = CollisionMethod(collision.Phase);
		auto it = m_EntityInstances.find(collision.Self);
		if (!m_Context || it == m_EntityInstances.end())
			return;
		const std::vector<uint32_t> ids = it->second;
		try
		{
			for (uint32_t id : ids)
			{
				// Like Unity, collision messages also reach disabled behaviours.
				const Instance* instance = FindInstance(id);
				if (!instance || !instance->Created || instance->Faulted || instance->Destroyed || instance->Destroying || !instance->Active || !instance->Class->Implements(method))
					continue;
				const int methodRef = instance->Class->GetMethodRef(method);
				const int selfRef = instance->SelfRef;
				ScriptError error;
				const ScopedCall call(*this, id, method);
				const bool dispatched = m_Context->ProtectedInvoke([&](lua_State* L) -> int {
					lua_rawgeti(L, LUA_REGISTRYINDEX, methodRef);
					lua_rawgeti(L, LUA_REGISTRYINDEX, selfRef);
					lua_createtable(L, 0, 5);
					lua_pushliteral(L, "entity");
					PushEntity(L, collision.Other);
					lua_rawset(L, -3);
					lua_pushliteral(L, "point");
					sol::stack::push(L, collision.Point);
					lua_rawset(L, -3);
					lua_pushliteral(L, "normal");
					sol::stack::push(L, collision.Normal);
					lua_rawset(L, -3);
					lua_pushliteral(L, "impulse");
					sol::stack::push(L, collision.Impulse);
					lua_rawset(L, -3);
					lua_pushliteral(L, "relativeVelocity");
					sol::stack::push(L, collision.RelativeVelocity);
					lua_rawset(L, -3);
					lua_call(L, 2, 0);
					return 0;
				}, error);
				if (!dispatched)
					Fault(id, ScriptMethodName(method), std::move(error));
			}
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	void ScriptSystem::DispatchTrigger(const ScriptTrigger& trigger)
	{
		const ScriptMethod method = TriggerMethod(trigger.Phase);
		auto it = m_EntityInstances.find(trigger.Self);
		if (!m_Context || it == m_EntityInstances.end())
			return;
		const std::vector<uint32_t> ids = it->second;
		try
		{
			for (uint32_t id : ids)
			{
				const Instance* instance = FindInstance(id);
				if (!instance || !instance->Created || instance->Faulted || instance->Destroyed || instance->Destroying || !instance->Active || !instance->Class->Implements(method))
					continue;
				const int methodRef = instance->Class->GetMethodRef(method);
				const int selfRef = instance->SelfRef;
				ScriptError error;
				const ScopedCall call(*this, id, method);
				const bool dispatched = m_Context->ProtectedInvoke([&](lua_State* L) -> int {
					lua_rawgeti(L, LUA_REGISTRYINDEX, methodRef);
					lua_rawgeti(L, LUA_REGISTRYINDEX, selfRef);
					PushEntity(L, trigger.Other);
					lua_call(L, 2, 0);
					return 0;
				}, error);
				if (!dispatched)
					Fault(id, ScriptMethodName(method), std::move(error));
			}
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	void ScriptSystem::DispatchJointBreak(const ScriptJointBreak& jointBreak)
	{
		auto it = m_EntityInstances.find(jointBreak.Self);
		if (!m_Context || it == m_EntityInstances.end())
			return;
		const std::vector<uint32_t> ids = it->second;
		try
		{
			for (uint32_t id : ids)
			{
				// Like collision messages, breaks reach disabled behaviours too.
				const Instance* instance = FindInstance(id);
				if (!instance || !instance->Created || instance->Faulted || instance->Destroyed || instance->Destroying || !instance->Active || !instance->Class->Implements(ScriptMethod::OnJointBreak))
					continue;
				const int methodRef = instance->Class->GetMethodRef(ScriptMethod::OnJointBreak);
				const int selfRef = instance->SelfRef;
				ScriptError error;
				const ScopedCall call(*this, id, ScriptMethod::OnJointBreak);
				const bool dispatched = m_Context->ProtectedInvoke([&](lua_State* L) -> int {
					lua_rawgeti(L, LUA_REGISTRYINDEX, methodRef);
					lua_rawgeti(L, LUA_REGISTRYINDEX, selfRef);
					lua_createtable(L, 0, 4);
					lua_pushliteral(L, "joint");
					lua_pushlstring(L, jointBreak.Joint.data(), jointBreak.Joint.size());
					lua_rawset(L, -3);
					lua_pushliteral(L, "connectedBody");
					if (jointBreak.Connected != entt::null)
						PushEntity(L, jointBreak.Connected);
					else
						lua_pushnil(L);
					lua_rawset(L, -3);
					lua_pushliteral(L, "force");
					lua_pushnumber(L, static_cast<lua_Number>(jointBreak.Force));
					lua_rawset(L, -3);
					lua_pushliteral(L, "torque");
					lua_pushnumber(L, static_cast<lua_Number>(jointBreak.Torque));
					lua_rawset(L, -3);
					lua_call(L, 2, 0);
					return 0;
				}, error);
				if (!dispatched)
					Fault(id, ScriptMethodName(ScriptMethod::OnJointBreak), std::move(error));
			}
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
		}
	}

	std::optional<Value> ScriptSystem::GetInstanceProperty(Entity entity, size_t scriptIndex, std::string_view name)
	{
		const Instance* instance = FindInstanceByEntry(entity.GetHandle(), scriptIndex);
		if (!instance || instance->Destroyed || instance->SelfRef == LUA_NOREF || !m_Context)
			return std::nullopt;
		const ScriptPropertyInfo* property = instance->Class->GetSchema().Find(name);
		const LuaValueType type = property ? LuaValueType::Of(*property) : LuaValueType();
		const int selfRef = instance->SelfRef;
		std::optional<Value> result;
		ScriptError error;
		const std::string key(name);
		// Raw reads only: allowed while the game is stopped in the debugger (the Inspector shows them).
		LuaContext::InspectionScope inspection(*m_Context);
		const bool read = m_Context->ProtectedInvoke([&](lua_State* L) -> int {
			lua_rawgeti(L, LUA_REGISTRYINDEX, selfRef);
			lua_pushlstring(L, key.data(), key.size());
			lua_rawget(L, -2);
			Result<Value> value = LuaValue::ToValue(L, -1, type);
			if (value.IsOk())
				result = std::move(value).GetValue();
			return 0;
		}, error);
		if (!read)
			return std::nullopt;
		return result;
	}

	Result<void> ScriptSystem::SetInstanceProperty(Entity entity, size_t scriptIndex, std::string_view name, const Value& value)
	{
		const Instance* instance = FindInstanceByEntry(entity.GetHandle(), scriptIndex);
		if (!instance || instance->Destroyed || instance->SelfRef == LUA_NOREF || !m_Context)
			return Error("no running script {} on '{}'", scriptIndex, entity ? entity.GetName() : std::string("<invalid>"));
		const ScriptPropertyInfo* property = instance->Class->GetSchema().Find(name);
		if (!property)
			return Error("{} declares no property '{}'", instance->Class->GetName(), name);
		Result<Value> converted = ScriptPropertySchema::CoerceOverride(*property, value);
		if (converted.IsError())
			return Error(converted.GetError());
		const int selfRef = instance->SelfRef;
		ScriptError error;
		const bool written = m_Context->ProtectedInvoke([&](lua_State* L) -> int {
			lua_rawgeti(L, LUA_REGISTRYINDEX, selfRef);
			lua_pushlstring(L, property->Name.data(), property->Name.size());
			LuaValue::Push(L, *converted, LuaValueType::Of(*property));
			lua_rawset(L, -3);
			return 0;
		}, error);
		if (!written)
			return Error(error.ToString());
		return {};
	}

	const ScriptError* ScriptSystem::GetInstanceFault(Entity entity, size_t scriptIndex) const
	{
		const Instance* instance = FindInstanceByEntry(entity.GetHandle(), scriptIndex);
		return instance && instance->LastError ? &*instance->LastError : nullptr;
	}

	size_t ScriptSystem::GetInstanceCount() const
	{
		return static_cast<size_t>(std::count_if(m_Instances.begin(), m_Instances.end(), [](const Instance& instance) { return instance.Created && !instance.Destroyed; }));
	}

	Result<std::vector<std::string>> ScriptSystem::Execute(std::string_view code, std::string_view chunkName)
	{
		if (!EnsureContext())
			return Error("scripts cannot run in scene '{}' (see the log)", m_Scene.GetName());
		try
		{
			return m_Context->Execute(code, chunkName);
		}
		catch (const LuaPanic& panic)
		{
			HandlePanic(panic);
			return Error("unrecoverable Lua error: {}", panic.what());
		}
	}

	LuaContext* ScriptSystem::GetLuaContext()
	{
		return EnsureContext() ? m_Context.get() : nullptr;
	}

	void ScriptSystem::AddDebugLine(const ScriptDebugLine& line)
	{
		if (m_DebugLines.size() >= MaxDebugLines)
		{
			if (!m_DebugLineWarningShown)
				MP_CORE_WARN("Scene '{}': more than {} debug lines; further lines are dropped", m_Scene.GetName(), MaxDebugLines);
			m_DebugLineWarningShown = true;
			return;
		}
		m_DebugLines.push_back(line);
	}

}
