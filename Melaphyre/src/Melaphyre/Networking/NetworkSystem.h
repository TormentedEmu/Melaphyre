#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Networking/NetworkCodec.h"
#include "Melaphyre/Networking/NetworkInterpolation.h"
#include "Melaphyre/Networking/NetworkProtocol.h"
#include "Melaphyre/Networking/NetworkSession.h"
#include "Melaphyre/Networking/NetworkTransport.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/Value.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Melaphyre {

	class Prefab;
	class Scene;

	// Receives a running scene's network events (the scripting and plugin modules' bridges). Called on the
	// main thread during the network system's frame start, in arrival order. On a server, a client's
	// OnPeerConnected comes only once it joined for good, and OnPeerDisconnected only for a client that was
	// announced; on a client, OnPeerDisconnected(0) also reports a connection that never completed.
	class INetworkEventHandler
	{
	public:
		virtual ~INetworkEventHandler() = default;
		virtual void OnPeerConnected(NetworkPeerId peer) = 0;
		virtual void OnPeerDisconnected(NetworkPeerId peer, NetworkDisconnectReason reason) = 0;
		// `target`: the networked entity the message was sent to, or entt::null for a scene-wide message.
		virtual void OnNetworkMessage(NetworkPeerId peer, const std::string& name, const Value& data, entt::entity target) = 0;
	};

	// Where an entity message goes (NetworkIdentity's SendToServer, SendToClients, SendToOwner).
	enum class NetworkEntityMessageTarget : uint8_t
	{
		Server = 0, // from its owner (a client, or a host's local client) to the server
		Clients,    // from the server to every client
		Owner       // from the server to the owner
	};

	// The networking of one running scene (Docs/Design/Networking.md §3.3, §6): a NetworkSession started by
	// a script, a command or the command line, the networked entities (spawned, bound, despawned, owned),
	// snapshots on a fixed tick and, on clients, interpolation. Dormant until a role starts; the session ends
	// with the scene. Main thread only.
	class NetworkSystem final : public ISceneSystem
	{
	public:
		static constexpr std::string_view Name = "Network";
		// After the UI (-200) and the scripts' frame start (-100), before plugins (-50): handlers see this
		// frame's events before the scripts' OnUpdate.
		static constexpr int32_t SystemOrder = -90;
		static constexpr uint32_t MaxTicksPerFrame = 4;
		// A changed entity goes into this many snapshots in a row (redundancy against loss).
		static constexpr uint32_t RedundantSnapshots = 3;

		static void Register();
		static void Unregister();
		// The running network system of a scene, or null.
		static NetworkSystem* Get(Scene& scene);

		explicit NetworkSystem(Scene& scene);
		~NetworkSystem() override;

		NetworkSystem(const NetworkSystem&) = delete;
		NetworkSystem& operator=(const NetworkSystem&) = delete;

		void OnRuntimeStop() override;
		void OnBeginFrame(Timestep timestep) override;
		void OnPostUpdate(Timestep timestep) override;
		void OnEntityDestroyed(Entity entity) override;
		void OnComponentRemoved(Entity entity, const ComponentInfo& component) override;

		// The settings of the next session (the active project's when the system was made, else defaults).
		const NetworkSettings& GetSettings() const { return m_Settings; }
		Result<void> SetSettings(const NetworkSettings& settings);

		// Starts a server (a host: with a local client) on address:port; returns the bound port.
		Result<uint16_t> StartServer(const std::string& address, uint16_t port, uint32_t maxClients, bool host);
		Result<void> Connect(const std::string& address, uint16_t port);
		// Ends any role at once (peers are told; no events follow on this side).
		void Disconnect();
		Result<void> Kick(NetworkPeerId peer);

		Result<void> Send(NetworkPeerId peer, std::string_view name, const Value& data, bool reliable);
		Result<void> Broadcast(std::string_view name, const Value& data, bool reliable);
		Result<void> SendEntityMessage(Entity entity, NetworkEntityMessageTarget target, std::string_view name, const Value& data, bool reliable);
		// Servers: instantiates `prefab` (asset `prefabHandle`; its root needs a NetworkIdentity), gives it the
		// next network ID and `owner`, and spawns it on every client.
		Result<Entity> Spawn(const Prefab& prefab, AssetHandle prefabHandle, std::optional<glm::vec3> position, std::optional<glm::quat> rotation, NetworkPeerId owner);
		Result<void> SetOwner(Entity entity, NetworkPeerId owner);
		// Whether this side owns the networked entity (its owner is the local peer).
		bool IsOwner(Entity entity) const;

		NetworkRole GetRole() const;
		// "Offline", "Connecting", "Client", "Server" or "Host".
		std::string_view GetStateName() const;
		bool IsServer() const;
		bool IsClient() const;
		bool IsHost() const { return GetRole() == NetworkRole::Host; }
		bool IsConnected() const;
		std::optional<NetworkPeerId> GetLocalPeer() const;
		uint16_t GetPort() const;
		uint64_t GetTick() const { return m_Tick; }
		std::vector<NetworkPeerId> GetPeers() const;
		std::optional<NetworkPeerStats> GetStats(NetworkPeerId peer) const;
		// The entity with a network ID (invalid when there is none).
		Entity FindEntity(uint32_t networkId) const;
		size_t GetNetworkedEntityCount() const { return m_Entities.size(); }
		// Why the last session of this scene ended (None while one runs or before the first).
		NetworkDisconnectReason GetLastDisconnectReason() const { return m_LastDisconnect; }
		// Whether a client session of this scene reached Connected at some point.
		bool HasEverConnected() const { return m_EverConnected; }

		void AddEventHandler(INetworkEventHandler& handler);
		void RemoveEventHandler(INetworkEventHandler& handler);

		// While the scene is paused (the editor's Play mode): answers the peers without running the game, so
		// they do not time out; what they send waits for the next frame.
		void KeepAlive();

		// Tests: each tick's first poll waits up to this long for a datagram instead of returning at once.
		void SetPollWait(uint32_t milliseconds) { m_PollWait = milliseconds; }
		// Tests: the real-time clock (seconds) of the session's handshake deadlines and rate limits; null
		// restores Platform::GetTime.
		void SetSessionClock(std::function<double()> clock) { m_SessionClock = std::move(clock); }
		// Tests: the transport of the next session (null restores CreateUdpTransport).
		void SetTransportFactory(std::function<Scope<NetworkTransport>()> factory) { m_TransportFactory = std::move(factory); }
		// Tests: the next network ID a server tries (wrap-around tests).
		void SetNextNetworkId(uint32_t next) { m_NextNetworkId = next; }
	private:
		struct NetworkedEntity
		{
			entt::entity Handle = entt::null;
			UUID EntityID = 0;
			AssetHandle Prefab = 0; // 0: placed in the scene (bound by its UUID)
			// Servers: what the last snapshot carried and when it changed.
			NetworkTransformState LastSent;
			bool HasSent = false;
			uint32_t ChangedAt = 0; // snapshot sequence
			// Clients: the server's states.
			TransformBuffer Samples;
		};

		// Entity references in message Values travel as network IDs.
		class EntityMapper final : public INetworkEntityMapper
		{
		public:
			explicit EntityMapper(const NetworkSystem& system)
				: m_System(system)
			{
			}

			std::optional<uint32_t> ToNetworkId(UUID entity) const override;
			UUID FromNetworkId(uint32_t networkId) const override;
		private:
			const NetworkSystem& m_System;
		};

		NetworkSessionSettings MakeSessionSettings(uint32_t maxClients) const;
		// Makes a session (or none) current; anything holding the old one's generation stops.
		void SetSession(Scope<NetworkSession> session);
		std::optional<uint32_t> AllocateNetworkId();
		// Whether `peer` was announced to the handlers and has since left, while the same frame's events are
		// still being delivered: what is sent to it is dropped rather than failing the caller.
		bool HasLeftThisFrame(NetworkPeerId peer) const;
		void ResetState();
		void EndSession(NetworkDisconnectReason reason);
		uint32_t Register(Entity entity, uint32_t networkId, AssetHandle prefab);
		void Unregister(uint32_t networkId);
		// The entity's replicated state: what its NetworkTransform syncs, or (`everything`, for spawns and
		// bindings) its whole local transform; plus its active state when the identity replicates it.
		// Non-finite values are left out (with a warning) and coordinates clamped to NetworkMaxCoordinate,
		// so one bad transform never disconnects every client.
		NetworkTransformState CaptureState(Entity entity, bool everything) const;
		void ApplyState(Entity entity, const NetworkTransformState& state);
		void MakeKinematic(Entity entity);
		Entity GetNetworked(Entity entity, std::string_view operation, std::string& error) const;

		void Tick();
		void HandleEvent(NetworkSessionEvent& event);
		void HandleJoin(NetworkPeerId peer);
		void HandleLeave(NetworkPeerId peer, NetworkDisconnectReason reason);
		void HandleMessage(NetworkSessionEvent& event);
		void HandleSpawn(const SpawnMessage& spawn);
		void HandleBind(const BindMessage& bind);
		void HandleDespawn(uint32_t networkId);
		void HandleOwner(const OwnerMessage& owner);
		void HandleSnapshot(const SnapshotMessage& snapshot);
		void HandleReady();
		void Interpolate();
		void SendSnapshot();

		// Delivers to a copy of the handler list (handlers may add or remove handlers).
		template<typename Function>
		void Deliver(Function&& function);
	private:
		Scene& m_Scene;
		NetworkSettings m_Settings;
		Scope<NetworkSession> m_Session;
		EntityMapper m_Mapper;
		std::map<uint32_t, NetworkedEntity> m_Entities;    // by network ID: snapshots in ID order
		std::unordered_map<UUID, uint32_t> m_NetworkIds;   // entity UUID -> network ID
		std::unordered_set<UUID> m_UnboundSceneEntities;   // clients: scene-placed entities the server has not bound yet
		std::unordered_set<AssetHandle> m_WarnedPrefabs;   // clients: unknown prefabs already reported
		std::vector<INetworkEventHandler*> m_Handlers;
		std::unordered_set<NetworkPeerId> m_AnnouncedPeers; // heard OnPeerConnected, not yet OnPeerDisconnected
		mutable std::unordered_set<UUID> m_WarnedStates;    // servers: entities whose transform was not finite
		NetworkClock m_Clock;
		double m_TickAccumulator = 0.0;
		double m_SendAccumulator = 0.0;
		uint64_t m_Tick = 0;
		uint32_t m_SnapshotSequence = 0;
		uint32_t m_NextNetworkId = 1;
		uint32_t m_PollWait = 0;
		std::function<double()> m_SessionClock;
		std::function<Scope<NetworkTransport>()> m_TransportFactory;
		// Bumped whenever m_Session changes: work that runs scripts (instantiation, activation, handlers)
		// checks it afterwards, because a script may have ended or replaced the session meanwhile.
		uint64_t m_SessionGeneration = 0;
		NetworkDisconnectReason m_LastDisconnect = NetworkDisconnectReason::None;
		bool m_TickedThisFrame = false;
		bool m_EverConnected = false;
		bool m_Stopping = false;
	};

}
