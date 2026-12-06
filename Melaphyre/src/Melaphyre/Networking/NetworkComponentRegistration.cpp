#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Networking/NetworkComponents.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <functional>
#include <span>
#include <string>
#include <vector>

// NetworkIdentity and NetworkTransform with the identity's methods for scripting, C# and remote
// control (Docs/Design/Networking.md §6.1). Registered from RegisterAllComponents().

namespace Melaphyre {

	namespace {

		// Lua and C# pass omitted trailing arguments as None.
		bool IsGiven(std::span<const Value> arguments, size_t index)
		{
			return index < arguments.size() && arguments[index].GetType() != ValueType::None;
		}

		Result<NetworkSystem*> PrepareCall(Scene& scene, entt::entity entity, std::span<const Value> arguments, size_t maxArguments, std::string_view method)
		{
			if (arguments.size() > maxArguments)
				return Error("NetworkIdentity.{}: expected at most {} argument(s), got {}", method, maxArguments, arguments.size());
			if (!scene.IsValid(Entity(entity, &scene)))
				return Error("NetworkIdentity.{}: the entity does not exist", method);
			NetworkSystem* network = NetworkSystem::Get(scene);
			if (!network)
				return Error("NetworkIdentity.{}: scene '{}' is not playing", method, scene.GetName());
			return network;
		}

		Result<Value> InvokeIsOwner(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			if (!arguments.empty())
				return Error("NetworkIdentity.IsOwner: expected no arguments, got {}", arguments.size());
			NetworkSystem* network = NetworkSystem::Get(scene);
			return Value::Bool(network && network->IsOwner(Entity(entity, &scene)));
		}

		// SendToServer, SendToClients, SendToOwner: (Name, Data?, Reliable? = true).
		Result<Value> SendEntityMessage(Scene& scene, entt::entity entity, std::span<const Value> arguments, NetworkEntityMessageTarget target, std::string_view method)
		{
			Result<NetworkSystem*> network = PrepareCall(scene, entity, arguments, 3, method);
			if (network.IsError())
				return Error(network.GetError());
			if (arguments.empty() || arguments[0].GetType() != ValueType::String)
				return Error("NetworkIdentity.{}: Name must be a string", method);
			bool reliable = true;
			if (IsGiven(arguments, 2))
			{
				Result<bool> flag = arguments[2].ToBool();
				if (flag.IsError())
					return Error("NetworkIdentity.{}: Reliable: {}", method, flag.GetError());
				reliable = *flag;
			}
			const Value data = arguments.size() > 1 ? arguments[1] : Value();
			if (Result<void> sent = (*network)->SendEntityMessage(Entity(entity, &scene), target, arguments[0].GetString(), data, reliable); sent.IsError())
				return Error("NetworkIdentity.{}: {}", method, sent.GetError());
			return Value();
		}

		Result<Value> InvokeSendToServer(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			return SendEntityMessage(scene, entity, arguments, NetworkEntityMessageTarget::Server, "SendToServer");
		}

		Result<Value> InvokeSendToClients(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			return SendEntityMessage(scene, entity, arguments, NetworkEntityMessageTarget::Clients, "SendToClients");
		}

		Result<Value> InvokeSendToOwner(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			return SendEntityMessage(scene, entity, arguments, NetworkEntityMessageTarget::Owner, "SendToOwner");
		}

		Result<Value> InvokeSetOwner(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<NetworkSystem*> network = PrepareCall(scene, entity, arguments, 1, "SetOwner");
			if (network.IsError())
				return Error(network.GetError());
			Result<int64_t> peer = arguments.empty() ? Result<int64_t>(Error("expected a peer ID")) : arguments[0].ToInt();
			if (peer.IsError() || *peer < 0 || *peer > static_cast<int64_t>(UINT32_MAX))
				return Error("NetworkIdentity.SetOwner: Peer must be a peer ID (0 = the server)");
			if (Result<void> set = (*network)->SetOwner(Entity(entity, &scene), static_cast<NetworkPeerId>(*peer)); set.IsError())
				return Error("NetworkIdentity.{}", set.GetError());
			return Value();
		}

		MethodInfo MakeMethod(std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType,
			std::function<Result<Value>(Scene&, entt::entity, std::span<const Value>)> invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			return method;
		}

		void AddIdentityMethods(ComponentInfo& info)
		{
			const std::vector<MethodParameter> message = { { "Name", ValueType::String }, { "Data", ValueType::None }, { "Reliable", ValueType::Bool } };
			info.Methods.push_back(MakeMethod("IsOwner", "Whether this side owns the networked entity (its owner is the local peer; a server owns what no client does).", {}, ValueType::Bool, InvokeIsOwner));
			info.Methods.push_back(MakeMethod("SendToServer", "Clients: sends a message to this entity's scripts on the server (OnNetworkEntityMessage). Only the owner may; Reliable defaults to true.", message, ValueType::None, InvokeSendToServer));
			info.Methods.push_back(MakeMethod("SendToClients", "Servers: sends a message to this entity's scripts on every client, a host's own client too (OnNetworkEntityMessage).", message, ValueType::None, InvokeSendToClients));
			info.Methods.push_back(MakeMethod("SendToOwner", "Servers: sends a message to this entity's scripts on its owner (OnNetworkEntityMessage).", message, ValueType::None, InvokeSendToOwner));
			info.Methods.push_back(MakeMethod("SetOwner", "Servers: gives the entity to a peer (0 = the server); every client learns it.", { { "Peer", ValueType::Int } }, ValueType::None, InvokeSetOwner));
		}

	}

	void RegisterNetworkComponents()
	{
		{
			ComponentBuilder<NetworkIdentityComponent> builder("NetworkIdentity", "Networking", "Makes the entity networked: the server spawns it on clients (or binds it when the scene holds it) and decides who owns it.");
			builder.DisplayName("Network Identity");
			// Set by the network system while a session runs (read-only, so scene files only ever hold 0; kept as
			// fields so the Inspector, remote control and C# see them).
			builder.Field("NetworkId", &NetworkIdentityComponent::NetworkId).ReadOnly().Tooltip("Set while a session runs; 0 = not networked");
			builder.Field("Owner", &NetworkIdentityComponent::Owner).ReadOnly().Tooltip("The peer that speaks for it; 0 = the server");
			builder.Field("DestroyWithOwner", &NetworkIdentityComponent::DestroyWithOwner).Tooltip("The server destroys it when its owner disconnects (else the server takes it over)");
			builder.Field("ReplicateActive", &NetworkIdentityComponent::ReplicateActive).Tooltip("Snapshots carry its active state");
			ComponentInfo& info = builder.Register();
			AddIdentityMethods(info);
		}
		{
			ComponentBuilder<NetworkTransformComponent> builder("NetworkTransform", "Networking", "Replicates the local transform of a networked entity from the server to the clients, interpolated between snapshots.");
			builder.DisplayName("Network Transform");
			builder.Field("SyncPosition", &NetworkTransformComponent::SyncPosition);
			builder.Field("SyncRotation", &NetworkTransformComponent::SyncRotation);
			builder.Field("SyncScale", &NetworkTransformComponent::SyncScale);
			builder.Field("Interpolate", &NetworkTransformComponent::Interpolate).Tooltip("Clients blend between snapshots, Network.InterpolationDelay behind the server; off: they jump to each one");
			builder.Register();
		}
	}

}
