#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaCoroutineScheduler.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

// Behaviour: what every instance of a script class has (self.entity, self.transform, coroutines,
// enabling) and the lifecycle callbacks scripts implement. The engine methods live in a prototype
// table that each class's Methods table copies (ScriptClass); they are C functions that find their
// instance through self.

namespace Melaphyre {

	namespace {

		struct Instance
		{
			ScriptSystem& System;
			uint32_t Id;
		};

		Instance RequireInstance(lua_State* L, std::string_view method)
		{
			ScriptSystem* system = LuaContext::From(L).GetScriptSystem();
			if (!system || LuaContext::From(L).IsLoadingDefinition())
				ScriptRaise(L, "self:{} requires a running scene", method);
			const uint32_t id = system->FindInstanceId(L, 1);
			if (id == 0)
				ScriptRaise(L, "{} must be called on a behaviour instance: self:{}(...)", method, method);
			return Instance{ *system, id };
		}

		int StartCoroutine(lua_State* L)
		{
			const Instance instance = RequireInstance(L, "StartCoroutine");
			if (lua_type(L, 2) != LUA_TFUNCTION)
				ScriptRaise(L, "self:StartCoroutine expects a function (got {})", LuaTypeName(L, 2));
			if (!instance.System.IsInstanceAlive(instance.Id))
				ScriptRaise(L, "self:StartCoroutine: the behaviour was destroyed or stopped by an error");
			const int argumentCount = lua_gettop(L) - 2;
			const uint32_t id = instance.System.GetCoroutines().Start(L, instance.Id, argumentCount);
			lua_pushinteger(L, static_cast<lua_Integer>(id));
			return 1;
		}

		int StopCoroutine(lua_State* L)
		{
			const Instance instance = RequireInstance(L, "StopCoroutine");
			if (!lua_isinteger(L, 2))
				ScriptRaise(L, "self:StopCoroutine expects the id StartCoroutine returned (got {})", LuaTypeName(L, 2));
			const lua_Integer id = lua_tointeger(L, 2);
			if (id > 0 && id <= static_cast<lua_Integer>(std::numeric_limits<uint32_t>::max()))
				instance.System.GetCoroutines().Stop(static_cast<uint32_t>(id), instance.Id);
			return 0;
		}

		int StopAllCoroutines(lua_State* L)
		{
			const Instance instance = RequireInstance(L, "StopAllCoroutines");
			instance.System.GetCoroutines().StopAll(instance.Id);
			return 0;
		}

		int IsEnabled(lua_State* L)
		{
			const Instance instance = RequireInstance(L, "IsEnabled");
			lua_pushboolean(L, instance.System.IsInstanceEnabled(instance.Id) ? 1 : 0);
			return 1;
		}

		int SetEnabled(lua_State* L)
		{
			const Instance instance = RequireInstance(L, "SetEnabled");
			if (lua_type(L, 2) != LUA_TBOOLEAN)
				ScriptRaise(L, "self:SetEnabled expects a boolean (got {})", LuaTypeName(L, 2));
			instance.System.SetInstanceEnabled(instance.Id, lua_toboolean(L, 2) != 0);
			return 0;
		}

		template<lua_CFunction Function>
		void AddMethod(LuaApiBinder& binder, int prototype, std::string_view name, std::string_view signature, std::string_view description)
		{
			lua_State* L = binder.GetState();
			const size_t member = binder.RecordMember("Behaviour", name, LuaApiKind::Method, signature, {}, description, true);
			lua_pushinteger(L, static_cast<lua_Integer>(binder.GetRegistry().GetMembers()[member].CoverageId));
			lua_pushcclosure(L, &LuaBinding::CoverageTrampoline<Function>, 1);
			lua_setfield(L, prototype, std::string(name).c_str());
		}

		void AddCallback(LuaApiBinder& binder, std::string_view name, std::string_view signature, std::string_view description)
		{
			binder.RecordMember("Behaviour", name, LuaApiKind::Callback, signature, {}, description, true);
		}

	}

	void RegisterBehaviourBindings(LuaApiBinder& binder)
	{
		binder.GetRegistry().AddType("Behaviour", LuaApiTypeKind::Class,
			"A script instance (self in the lifecycle callbacks): the class table returned by the script, with its Properties copied into fields.");
		binder.RecordMember("Behaviour", "entity", LuaApiKind::Field, {}, "Entity", "The entity the behaviour is attached to (set before OnCreate).", true);
		binder.RecordMember("Behaviour", "transform", LuaApiKind::Field, {}, "Transform", "The entity's transform (set before OnCreate).", true);

		lua_State* L = binder.GetState();
		lua_createtable(L, 0, 5);
		const int prototype = lua_gettop(L);
		AddMethod<&StartCoroutine>(binder, prototype, "StartCoroutine", "(routine: fun(...), ...: any): integer",
			"Runs routine as a coroutine owned by this behaviour, right away until its first wait; returns its id. Stopped when the behaviour is destroyed, its entity is deactivated, or it fails.");
		AddMethod<&StopCoroutine>(binder, prototype, "StopCoroutine", "(id: integer)", "Stops one of this behaviour's coroutines (unknown ids are ignored).");
		AddMethod<&StopAllCoroutines>(binder, prototype, "StopAllCoroutines", "()", "Stops every coroutine of this behaviour.");
		AddMethod<&IsEnabled>(binder, prototype, "IsEnabled", "(): boolean", "Whether the behaviour is enabled (receives updates).");
		AddMethod<&SetEnabled>(binder, prototype, "SetEnabled", "(enabled: boolean)", "Enables or disables the behaviour; OnEnable/OnDisable run at once. Coroutines keep running.");
		binder.GetContext().GetBindingRefs()["@Behaviour"] = luaL_ref(L, LUA_REGISTRYINDEX);

		AddCallback(binder, "OnCreate", "()", "Called once when the instance is created (its entity is active), before OnEnable. Unity's Awake.");
		AddCallback(binder, "OnStart", "()", "Called once before the first OnFixedUpdate/OnUpdate, at the start of the frame after creation.");
		AddCallback(binder, "OnUpdate", "(dt: number)", "Called every frame with the scaled frame time.");
		AddCallback(binder, "OnFixedUpdate", "(dt: number)", "Called every fixed step (before physics) with the fixed timestep.");
		AddCallback(binder, "OnLateUpdate", "(dt: number)", "Called every frame after every OnUpdate.");
		AddCallback(binder, "OnEnable", "()", "Called when the behaviour becomes enabled and its entity active.");
		AddCallback(binder, "OnDisable", "()", "Called when the behaviour is disabled, its entity deactivated, or before OnDestroy.");
		AddCallback(binder, "OnDestroy", "()", "Called when the entity or the script is removed, or the scene stops.");
		AddCallback(binder, "OnCollisionEnter", "(collision: Collision)", "Called when a collision starts (collision.entity, .point, .normal, .impulse, .relativeVelocity).");
		AddCallback(binder, "OnCollisionStay", "(collision: Collision)", "Called every physics step while a collision lasts.");
		AddCallback(binder, "OnCollisionExit", "(collision: Collision)", "Called when a collision ends.");
		AddCallback(binder, "OnTriggerEnter", "(other: Entity)", "Called when another collider enters a trigger.");
		AddCallback(binder, "OnTriggerStay", "(other: Entity)", "Called every physics step while another collider is inside a trigger.");
		AddCallback(binder, "OnTriggerExit", "(other: Entity)", "Called when another collider leaves a trigger.");
		AddCallback(binder, "OnJointBreak", "(info: JointBreak)", "Called when a joint of this entity breaks (its BreakForce or BreakTorque was exceeded); the joint component is removed right after.");

		binder.GetRegistry().AddType("JointBreak", LuaApiTypeKind::Table, "The table passed to OnJointBreak (a new table per call).");
		binder.RecordMember("JointBreak", "joint", LuaApiKind::Field, {}, "string", "The joint's component name (\"HingeJoint\", ...).", true);
		binder.RecordMember("JointBreak", "connectedBody", LuaApiKind::Field, {}, "Entity|nil", "The connected entity, or nil when the joint held on to the world.", true);
		binder.RecordMember("JointBreak", "force", LuaApiKind::Field, {}, "number", "The force (N) in the step that broke the joint.", true);
		binder.RecordMember("JointBreak", "torque", LuaApiKind::Field, {}, "number", "The torque (N m) in the step that broke the joint.", true);

		binder.GetRegistry().AddType("Collision", LuaApiTypeKind::Table, "The table passed to OnCollisionEnter/Stay/Exit (a new table per call).");
		binder.RecordMember("Collision", "entity", LuaApiKind::Field, {}, "Entity", "The other entity.", true);
		binder.RecordMember("Collision", "point", LuaApiKind::Field, {}, "Vec3", "A world-space contact point.", true);
		binder.RecordMember("Collision", "normal", LuaApiKind::Field, {}, "Vec3", "The contact normal, pointing away from the other entity.", true);
		binder.RecordMember("Collision", "impulse", LuaApiKind::Field, {}, "Vec3", "The impulse applied to resolve the contact.", true);
		binder.RecordMember("Collision", "relativeVelocity", LuaApiKind::Field, {}, "Vec3", "The relative velocity of the two bodies.", true);

		binder.Namespace("Coroutine", "Waits for coroutines started with self:StartCoroutine. A plain coroutine.yield() waits one frame.")
			.RawFunction("WaitForSeconds", "(seconds: number)", "Waits the given scaled game time (stops while Time.timeScale is 0).", &LuaCoroutineScheduler::WaitForSeconds)
			.RawFunction("WaitForFrames", "(frames: integer)", "Waits the given number of frames.", &LuaCoroutineScheduler::WaitForFrames)
			.RawFunction("WaitUntil", "(predicate: fun(): boolean)", "Waits until predicate() returns a truthy value (checked once per frame).", &LuaCoroutineScheduler::WaitUntil);
	}

}
