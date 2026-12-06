#include "mppch.h"
#include "ScriptUIBridge.h"

#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

namespace Melaphyre {

	namespace {

		// Pushes the event's value and returns how many values that is (0 for events without one).
		int PushValue(lua_State* L, const UIEvent& event)
		{
			switch (event.ValueKind)
			{
				case UIEventValue::Number: lua_pushnumber(L, static_cast<lua_Number>(event.Number)); return 1;
				case UIEventValue::Bool: lua_pushboolean(L, event.Flag ? 1 : 0); return 1;
				case UIEventValue::Vector: sol::stack::push(L, event.Vector); return 1;
				case UIEventValue::None: return 0;
			}
			return 0;
		}

	}

	ScriptUIBridge::ScriptUIBridge(ScriptSystem& scripts)
		: m_Scripts(scripts)
	{
	}

	void ScriptUIBridge::OnUIEvent(const UIEvent& event)
	{
		Scene& scene = m_Scripts.GetScene();
		const Entity entity(event.Entity, &scene);
		// An element destroyed (or a recycled handle) since the event happened gets nothing.
		if (!scene.IsValid(entity) || entity.GetUUID() != event.EntityID || !m_Scripts.GetExistingLuaContext())
			return;
		try
		{
			SendToBehaviours(event.Entity, event);
			// Cancel bubbles up to the ancestors, so the panel of a menu can close itself.
			if (event.Type == UIEventType::Cancel)
			{
				std::vector<std::pair<entt::entity, UUID>> ancestors;
				for (Entity parent = entity.GetParent(); parent; parent = parent.GetParent())
					ancestors.emplace_back(parent.GetHandle(), parent.GetUUID());
				for (const auto& [handle, id] : ancestors)
				{
					const Entity ancestor(handle, &scene);
					if (scene.IsValid(ancestor) && ancestor.GetUUID() == id)
						SendToBehaviours(handle, event);
				}
			}
			CallListeners(event);
		}
		catch (const LuaPanic& panic)
		{
			m_Scripts.HandlePanic(panic);
		}
	}

	void ScriptUIBridge::SendToBehaviours(entt::entity entity, const UIEvent& event)
	{
		LuaContext* context = m_Scripts.GetExistingLuaContext();
		if (!context)
			return;
		const std::string method = fmt::format("On{}", UIEventTypeName(event.Type));
		ScriptError error;
		// SendMessage faults the behaviours that fail; only pushing the value can fail out here.
		const bool sent = context->ProtectedInvoke([&](lua_State* L) -> int {
			const int count = PushValue(L, event);
			m_Scripts.SendMessage(L, entity, method, count);
			return 0;
		}, error);
		if (!sent)
		{
			error.Context = fmt::format("UI event {}", UIEventTypeName(event.Type));
			MP_CORE_ERROR("{}", error.ToString());
		}
	}

	void ScriptUIBridge::CallListeners(const UIEvent& event)
	{
		// The ids first: listeners may add or remove listeners while they run.
		std::vector<int64_t> matching;
		for (const Listener& listener : m_Listeners)
		{
			if (listener.Entity == event.Entity && listener.EntityID == event.EntityID && listener.Type == event.Type)
				matching.push_back(listener.Id);
		}
		for (const int64_t id : matching)
		{
			LuaContext* context = m_Scripts.GetExistingLuaContext();
			const auto listener = std::find_if(m_Listeners.begin(), m_Listeners.end(), [id](const Listener& candidate) { return candidate.Id == id; });
			if (!context || listener == m_Listeners.end())
				continue;
			const int functionRef = listener->FunctionRef;
			ScriptError error;
			const bool called = context->ProtectedInvoke([&](lua_State* L) -> int {
				lua_rawgeti(L, LUA_REGISTRYINDEX, functionRef);
				PushEntity(L, event.Entity);
				const int count = PushValue(L, event);
				lua_call(L, 1 + count, 0);
				return 0;
			}, error);
			if (called)
				continue;
			const Entity entity(event.Entity, &m_Scripts.GetScene());
			const std::string name = m_Scripts.GetScene().IsValid(entity) ? entity.GetName() : std::string("?");
			error.Context = fmt::format("UI listener {} ({}) of entity '{}' ({}), removed", id, UIEventTypeName(event.Type), name, event.EntityID);
			MP_CORE_ERROR("{}{}{}", error.ToString(), error.Traceback.empty() ? "" : "\n", error.Traceback);
			RemoveListener(context->GetState(), id);
		}
	}

	int64_t ScriptUIBridge::AddListener(lua_State* L, entt::entity entity, UIEventType type)
	{
		Listener listener;
		listener.Id = m_NextId++;
		listener.Entity = entity;
		listener.EntityID = Entity(entity, &m_Scripts.GetScene()).GetUUID();
		listener.Type = type;
		listener.FunctionRef = luaL_ref(L, LUA_REGISTRYINDEX);
		m_Listeners.push_back(listener);
		return listener.Id;
	}

	bool ScriptUIBridge::RemoveListener(lua_State* L, int64_t id)
	{
		const auto listener = std::find_if(m_Listeners.begin(), m_Listeners.end(), [id](const Listener& candidate) { return candidate.Id == id; });
		if (listener == m_Listeners.end())
			return false;
		luaL_unref(L, LUA_REGISTRYINDEX, listener->FunctionRef);
		m_Listeners.erase(listener);
		return true;
	}

	void ScriptUIBridge::OnEntityDestroyed(entt::entity entity)
	{
		LuaContext* context = m_Scripts.GetExistingLuaContext();
		std::erase_if(m_Listeners, [&](const Listener& listener) {
			if (listener.Entity != entity)
				return false;
			if (context)
				luaL_unref(context->GetState(), LUA_REGISTRYINDEX, listener.FunctionRef);
			return true;
		});
	}

	void ScriptUIBridge::RemoveAllListeners()
	{
		if (LuaContext* context = m_Scripts.GetExistingLuaContext())
		{
			for (const Listener& listener : m_Listeners)
				luaL_unref(context->GetState(), LUA_REGISTRYINDEX, listener.FunctionRef);
		}
		m_Listeners.clear();
	}

}
