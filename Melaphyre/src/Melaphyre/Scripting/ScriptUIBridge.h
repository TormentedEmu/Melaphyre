#pragma once

#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/UI/UISystem.h"

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

struct lua_State;

namespace Melaphyre {

	class ScriptSystem;

	// Delivers the UI events of a running scene to Lua (Docs/Design/UI.md §11): first to the behaviour
	// methods of the element's own scripts (OnClick(), OnValueChanged(value), ...; OnCancel also reaches
	// the element's ancestors), then to the listeners scripts added with UI.AddListener (fn(entity,
	// value)) in the order they were added. A listener that raises an error is logged and removed;
	// listeners of destroyed entities are dropped.
	class ScriptUIBridge final : public IUIEventHandler
	{
	public:
		explicit ScriptUIBridge(ScriptSystem& scripts);

		void OnUIEvent(const UIEvent& event) override;

		// UI.AddListener: takes the Lua function on the top of `L`'s stack (popped). Returns the listener id.
		int64_t AddListener(lua_State* L, entt::entity entity, UIEventType type);
		// False when no listener has that id (removed already, or never added).
		bool RemoveListener(lua_State* L, int64_t id);
		void OnEntityDestroyed(entt::entity entity);
		// Releases every listener (before the Lua state closes).
		void RemoveAllListeners();
		size_t GetListenerCount() const { return m_Listeners.size(); }
	private:
		struct Listener
		{
			int64_t Id = 0;
			entt::entity Entity = entt::null;
			UUID EntityID = 0;
			UIEventType Type = UIEventType::Click;
			int FunctionRef = -2; // LUA_NOREF
		};

		void SendToBehaviours(entt::entity entity, const UIEvent& event);
		void CallListeners(const UIEvent& event);
	private:
		ScriptSystem& m_Scripts;
		std::vector<Listener> m_Listeners; // in the order they were added
		int64_t m_NextId = 1;
	};

}
