#include "mppch.h"
#include "PluginNetworkBridge.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/PluginInterop.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>

namespace Melaphyre {

	namespace {

		std::string Dump(const nlohmann::json& json)
		{
			return json.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		}

		// The argument at `index`; null when it is missing or JSON null (the function's default).
		const nlohmann::json* Argument(const nlohmann::json& arguments, size_t index)
		{
			return index < arguments.size() && !arguments[index].is_null() ? &arguments[index] : nullptr;
		}

		Result<int64_t> IntegerArgument(const nlohmann::json& arguments, size_t index, std::string_view name, int64_t minimum, int64_t maximum, std::optional<int64_t> fallback = std::nullopt)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
			{
				if (fallback)
					return *fallback;
				return Error("{} is required", name);
			}
			if (!value->is_number_integer())
				return Error("{} must be a whole number", name);
			const int64_t number = value->is_number_unsigned() && value->get<uint64_t>() > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : value->get<int64_t>();
			if (number < minimum || number > maximum)
				return Error("{} must be {} to {} (got {})", name, minimum, maximum, number);
			return number;
		}

		Result<std::string> StringArgument(const nlohmann::json& arguments, size_t index, std::string_view name, std::optional<std::string> fallback = std::nullopt)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
			{
				if (fallback)
					return *fallback;
				return Error("{} is required", name);
			}
			if (!value->is_string())
				return Error("{} must be a string", name);
			return value->get<std::string>();
		}

		Result<bool> ReliableArgument(const nlohmann::json& arguments, size_t index)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
				return true;
			if (!value->is_boolean())
				return Error("reliable must be true or false");
			return value->get<bool>();
		}

		Result<Value> TypedArgument(const nlohmann::json& arguments, size_t index, ValueType type, std::string_view name)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
				return Value();
			ValueReadContext read;
			read.ExpectedType = type;
			Result<Value> converted = ValueFromJson(*value, read);
			if (converted.IsError())
				return Error("{}: {}", name, converted.GetError());
			return converted;
		}

		nlohmann::json StateJson(const NetworkSystem& network)
		{
			const std::optional<NetworkPeerId> local = network.GetLocalPeer();
			return nlohmann::json{ { "state", std::string(network.GetStateName()) },
				{ "isServer", network.IsServer() },
				{ "isClient", network.IsClient() },
				{ "isHost", network.IsHost() },
				{ "isConnected", network.IsConnected() },
				{ "localPeer", local ? nlohmann::json(*local) : nlohmann::json(nullptr) },
				{ "port", network.GetPort() },
				{ "tick", network.GetTick() } };
		}

		// The first error among the results of argument conversions, or nullopt.
		template<typename... Results>
		std::optional<std::string> FirstError(const Results&... results)
		{
			std::optional<std::string> error;
			const auto check = [&error](const auto& result) {
				if (!error && result.IsError())
					error = result.GetError();
			};
			(check(results), ...);
			return error;
		}

		Result<nlohmann::json> Start(NetworkSystem& network, const nlohmann::json& arguments, bool host)
		{
			const NetworkSettings& settings = network.GetSettings();
			Result<int64_t> port = IntegerArgument(arguments, 0, "port", 0, 65535, settings.Port);
			Result<int64_t> maxClients = IntegerArgument(arguments, 1, "maxClients", 1, NetworkSettings::MaxClientsLimit, settings.MaxClients);
			Result<std::string> address = StringArgument(arguments, 2, "address", settings.BindAddress);
			if (std::optional<std::string> error = FirstError(port, maxClients, address))
				return Error(*error);
			Result<uint16_t> bound = network.StartServer(*address, static_cast<uint16_t>(*port), static_cast<uint32_t>(*maxClients), host);
			if (bound.IsError())
				return Error(bound.GetError());
			return nlohmann::json(*bound);
		}

		Result<nlohmann::json> Spawn(NetworkSystem& network, const nlohmann::json& arguments)
		{
			Result<std::string> reference = StringArgument(arguments, 0, "prefab");
			if (reference.IsError())
				return Error(reference.GetError());
			// An asset ID (memory assets included) or reference text ("Assets/Prefabs/Player.prefab").
			AssetHandle handle = 0;
			uint64_t id = 0;
			const auto [end, parseError] = std::from_chars(reference->data(), reference->data() + reference->size(), id);
			if (parseError == std::errc() && end == reference->data() + reference->size())
			{
				handle = UUID(id);
			}
			else
			{
				Result<AssetHandle> resolved = AssetManager::GetActive().ResolveReference(*reference, AssetType::Prefab);
				if (resolved.IsError())
					return Error("prefab: {}", resolved.GetError());
				handle = *resolved;
			}
			Ref<Prefab> prefab = AssetManager::GetAssetType(handle) == AssetType::Prefab ? AssetManager::GetAsset<Prefab>(handle) : nullptr;
			if (!prefab)
				return Error("prefab: '{}' is not a prefab", *reference);
			Result<Value> position = TypedArgument(arguments, 1, ValueType::Vec3, "position");
			Result<Value> rotation = TypedArgument(arguments, 2, ValueType::Quat, "rotation");
			Result<int64_t> owner = IntegerArgument(arguments, 3, "owner", 0, UINT32_MAX, 0);
			if (std::optional<std::string> error = FirstError(position, rotation, owner))
				return Error(*error);
			const std::optional<glm::vec3> place = position->IsNone() ? std::nullopt : std::optional<glm::vec3>(position->GetVec3());
			const std::optional<glm::quat> turn = rotation->IsNone() ? std::nullopt : std::optional<glm::quat>(rotation->GetQuat());
			Result<Entity> entity = network.Spawn(*prefab, handle, place, turn, static_cast<NetworkPeerId>(*owner));
			if (entity.IsError())
				return Error(entity.GetError());
			return nlohmann::json(std::to_string(static_cast<uint64_t>(entity->GetUUID())));
		}

		Result<nlohmann::json> Message(NetworkSystem& network, const nlohmann::json& arguments, bool broadcast)
		{
			const size_t first = broadcast ? 0 : 1;
			Result<int64_t> peer = broadcast ? Result<int64_t>(0) : IntegerArgument(arguments, 0, "peer", 0, UINT32_MAX);
			Result<std::string> name = StringArgument(arguments, first, "name");
			Result<Value> data = TypedArgument(arguments, first + 1, ValueType::None, "data");
			Result<bool> reliable = ReliableArgument(arguments, first + 2);
			if (std::optional<std::string> error = FirstError(peer, name, data, reliable))
				return Error(*error);
			Result<void> sent = broadcast ? network.Broadcast(*name, *data, *reliable) : network.Send(static_cast<NetworkPeerId>(*peer), *name, *data, *reliable);
			if (sent.IsError())
				return Error(sent.GetError());
			return nlohmann::json(nullptr);
		}

		Result<nlohmann::json> Stats(NetworkSystem& network, const nlohmann::json& arguments)
		{
			Result<int64_t> peer = IntegerArgument(arguments, 0, "peer", 0, UINT32_MAX);
			if (peer.IsError())
				return Error(peer.GetError());
			const std::optional<NetworkPeerStats> stats = network.GetStats(static_cast<NetworkPeerId>(*peer));
			if (!stats)
				return nlohmann::json(nullptr);
			return nlohmann::json{ { "rtt", stats->RoundTripTime },
				{ "loss", stats->PacketLoss },
				{ "bytesSent", stats->BytesSent },
				{ "bytesReceived", stats->BytesReceived },
				{ "messagesSent", stats->MessagesSent },
				{ "messagesReceived", stats->MessagesReceived },
				{ "rejected", stats->Rejected } };
		}

		Result<nlohmann::json> Dispatch(NetworkSystem& network, std::string_view function, const nlohmann::json& arguments)
		{
			if (function == "State")
				return StateJson(network);
			if (function == "StartServer" || function == "StartHost")
				return Start(network, arguments, function == "StartHost");
			if (function == "Connect")
			{
				Result<std::string> address = StringArgument(arguments, 0, "address");
				Result<int64_t> port = IntegerArgument(arguments, 1, "port", 1, 65535, network.GetSettings().Port);
				if (std::optional<std::string> error = FirstError(address, port))
					return Error(*error);
				if (Result<void> connecting = network.Connect(*address, static_cast<uint16_t>(*port)); connecting.IsError())
					return Error(connecting.GetError());
				return nlohmann::json(nullptr);
			}
			if (function == "Disconnect")
			{
				network.Disconnect();
				return nlohmann::json(nullptr);
			}
			if (function == "Kick")
			{
				Result<int64_t> peer = IntegerArgument(arguments, 0, "peer", 0, UINT32_MAX);
				if (peer.IsError())
					return Error(peer.GetError());
				if (Result<void> kicked = network.Kick(static_cast<NetworkPeerId>(*peer)); kicked.IsError())
					return Error(kicked.GetError());
				return nlohmann::json(nullptr);
			}
			if (function == "Send" || function == "Broadcast")
				return Message(network, arguments, function == "Broadcast");
			if (function == "Spawn")
				return Spawn(network, arguments);
			if (function == "GetPeers")
				return nlohmann::json(network.GetPeers());
			if (function == "GetStats")
				return Stats(network, arguments);
			return Error("there is no such function");
		}

	}

	PluginNetworkBridge::PluginNetworkBridge(Scene& scene)
		: m_Scene(scene)
	{
	}

	void PluginNetworkBridge::OnPeerConnected(NetworkPeerId peer)
	{
		Forward(Interop::NetworkEventPeerConnected, peer, {}, {}, 0);
	}

	void PluginNetworkBridge::OnPeerDisconnected(NetworkPeerId peer, NetworkDisconnectReason reason)
	{
		Forward(Interop::NetworkEventPeerDisconnected, peer, NetworkDisconnectReasonName(reason), {}, 0);
	}

	void PluginNetworkBridge::OnNetworkMessage(NetworkPeerId peer, const std::string& name, const Value& data, entt::entity target)
	{
		if (!DotNetHost::IsRunning() || !PluginManager::HasLoadedPlugins())
			return;
		uint64_t targetId = 0;
		if (target != entt::entity(entt::null))
		{
			const Entity entity(target, &m_Scene);
			// A target destroyed since the message arrived gets nothing.
			if (!m_Scene.IsValid(entity))
				return;
			targetId = static_cast<uint64_t>(entity.GetUUID());
		}
		Forward(Interop::NetworkEventMessage, peer, name, Dump(ValueToJson(data)), targetId);
	}

	void PluginNetworkBridge::Forward(int32_t kind, NetworkPeerId peer, std::string_view name, std::string_view dataJson, uint64_t target)
	{
		if (!DotNetHost::IsRunning() || !PluginManager::HasLoadedPlugins())
			return;
		PluginManager::ContextSceneScope scope(&m_Scene);
		DotNetHost::GetManagedApi().OnNetworkEvent(kind, peer, Interop::ToInteropString(name), Interop::ToInteropString(dataJson), target);
	}

	Result<nlohmann::json> InvokeNetworkFunction(Scene& scene, std::string_view function, const nlohmann::json& arguments)
	{
		NetworkSystem* network = NetworkSystem::Get(scene);
		if (!network)
			return Error("scene '{}' is not playing", scene.GetName());
		return Dispatch(*network, function, arguments);
	}

}
