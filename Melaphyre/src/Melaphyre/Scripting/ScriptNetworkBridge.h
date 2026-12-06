#pragma once

#include "Melaphyre/Networking/NetworkSystem.h"

#include <string>

namespace Melaphyre {

	class ScriptSystem;

	// Delivers a running scene's network events to Lua (Docs/Design/Networking.md §8.1): OnPeerConnected(peer),
	// OnPeerDisconnected(peer, reason) and scene-wide OnNetworkMessage(peer, name, data) reach every enabled
	// behaviour that implements them, in creation order. A message sent to an entity reaches only that
	// entity's behaviours, as OnNetworkEntityMessage(peer, name, data): a separate callback, so a scene-wide
	// message (which any peer may send) never looks like one the server checked against the entity's owner.
	// Errors fault the receiving behaviour, like SendMessage.
	class ScriptNetworkBridge final : public INetworkEventHandler
	{
	public:
		explicit ScriptNetworkBridge(ScriptSystem& scripts);

		void OnPeerConnected(NetworkPeerId peer) override;
		void OnPeerDisconnected(NetworkPeerId peer, NetworkDisconnectReason reason) override;
		void OnNetworkMessage(NetworkPeerId peer, const std::string& name, const Value& data, entt::entity target) override;
	private:
		ScriptSystem& m_Scripts;
	};

}
