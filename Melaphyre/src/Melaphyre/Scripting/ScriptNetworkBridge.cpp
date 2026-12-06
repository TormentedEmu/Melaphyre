#include "mppch.h"
#include "ScriptNetworkBridge.h"

#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <functional>
#include <string_view>

namespace Melaphyre {

	namespace {

		// Pushes a callback's arguments and returns how many.
		using PushArguments = std::function<int(lua_State*)>;

		// Calls `method` on the behaviours of `target` (entt::null: of the whole scene).
		void Deliver(ScriptSystem& scripts, std::string_view method, const PushArguments& push, entt::entity target)
		{
			LuaContext* context = scripts.GetExistingLuaContext();
			if (!context)
				return;
			try
			{
				ScriptError error;
				// SendMessage faults the behaviours that fail; only pushing the values can fail out here.
				const bool sent = context->ProtectedInvoke([&](lua_State* L) -> int {
					const int count = push(L);
					if (target == entt::entity(entt::null))
						scripts.BroadcastMessage(L, method, count);
					else
						scripts.SendMessage(L, target, method, count);
					return 0;
				}, error);
				if (!sent)
				{
					error.Context = fmt::format("network event {}", method);
					MP_CORE_ERROR("{}", error.ToString());
				}
			}
			catch (const LuaPanic& panic)
			{
				scripts.HandlePanic(panic);
			}
		}

	}

	ScriptNetworkBridge::ScriptNetworkBridge(ScriptSystem& scripts)
		: m_Scripts(scripts)
	{
	}

	void ScriptNetworkBridge::OnPeerConnected(NetworkPeerId peer)
	{
		const auto push = [peer](lua_State* L) {
			lua_pushinteger(L, static_cast<lua_Integer>(peer));
			return 1;
		};
		Deliver(m_Scripts, "OnPeerConnected", push, entt::null);
	}

	void ScriptNetworkBridge::OnPeerDisconnected(NetworkPeerId peer, NetworkDisconnectReason reason)
	{
		const auto push = [peer, reason](lua_State* L) {
			lua_pushinteger(L, static_cast<lua_Integer>(peer));
			const std::string_view name = NetworkDisconnectReasonName(reason);
			lua_pushlstring(L, name.data(), name.size());
			return 2;
		};
		Deliver(m_Scripts, "OnPeerDisconnected", push, entt::null);
	}

	void ScriptNetworkBridge::OnNetworkMessage(NetworkPeerId peer, const std::string& name, const Value& data, entt::entity target)
	{
		// A target destroyed since the message arrived gets nothing.
		if (target != entt::entity(entt::null) && !m_Scripts.GetScene().IsValid(Entity(target, &m_Scripts.GetScene())))
			return;
		const auto push = [&](lua_State* L) {
			lua_pushinteger(L, static_cast<lua_Integer>(peer));
			lua_pushlstring(L, name.data(), name.size());
			LuaValue::Push(L, data);
			return 3;
		};
		if (target == entt::entity(entt::null))
			Deliver(m_Scripts, "OnNetworkMessage", push, target);
		else
			Deliver(m_Scripts, "OnNetworkEntityMessage", push, target);
	}

}
