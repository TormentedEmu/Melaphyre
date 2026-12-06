#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Networking/NetworkSystem.h"

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>

namespace Melaphyre {

	class Scene;

	// Forwards a playing scene's network events to the loaded C# plugins (ManagedApi::OnNetworkEvent),
	// with the scene as their context scene (Docs/Design/Networking.md §8.2). Message data travels as
	// component JSON (entities as ID strings). Costs nothing while no plugin is loaded.
	class PluginNetworkBridge final : public INetworkEventHandler
	{
	public:
		explicit PluginNetworkBridge(Scene& scene);

		void OnPeerConnected(NetworkPeerId peer) override;
		void OnPeerDisconnected(NetworkPeerId peer, NetworkDisconnectReason reason) override;
		void OnNetworkMessage(NetworkPeerId peer, const std::string& name, const Value& data, entt::entity target) override;
	private:
		void Forward(int32_t kind, NetworkPeerId peer, std::string_view name, std::string_view dataJson, uint64_t target);
	private:
		Scene& m_Scene;
	};

	// The functions of NativeApi::InvokeNetworkJson on a scene's network: `arguments` is a JSON array; the
	// result is the function's JSON result or an error (the caller names the function).
	Result<nlohmann::json> InvokeNetworkFunction(Scene& scene, std::string_view function, const nlohmann::json& arguments);

}
