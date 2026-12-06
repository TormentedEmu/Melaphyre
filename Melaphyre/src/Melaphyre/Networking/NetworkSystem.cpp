#include "mppch.h"
#include "NetworkSystem.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Networking/NetworkComponents.h"
#include "Melaphyre/Networking/NetworkIds.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		// Smaller changes are not worth a snapshot entry.
		constexpr float PositionEpsilon = 1e-4f;
		constexpr float ScaleEpsilon = 1e-4f;
		constexpr float RotationEpsilon = 1e-7f; // 1 - |dot|
		// Ticks are counted with a little slack, so a frame of exactly one tick period runs one tick.
		constexpr double TickTolerance = 1e-4;

		constexpr uint8_t TransformBits = NetworkTransformState::HasPosition | NetworkTransformState::HasRotation | NetworkTransformState::HasScale;

		Scope<ISceneSystem> CreateNetworkSystem(Scene& scene)
		{
			return CreateScope<NetworkSystem>(scene);
		}

		bool SameState(const NetworkTransformState& a, const NetworkTransformState& b)
		{
			if (a.Mask != b.Mask)
				return false;
			if (a.Has(NetworkTransformState::HasPosition) && glm::any(glm::greaterThan(glm::abs(a.Position - b.Position), glm::vec3(PositionEpsilon))))
				return false;
			if (a.Has(NetworkTransformState::HasScale) && glm::any(glm::greaterThan(glm::abs(a.Scale - b.Scale), glm::vec3(ScaleEpsilon))))
				return false;
			if (a.Has(NetworkTransformState::HasRotation) && 1.0f - std::abs(glm::dot(a.Rotation, b.Rotation)) > RotationEpsilon)
				return false;
			return true;
		}

		NetworkSettings ProjectNetworkSettings()
		{
			const Ref<Project>& project = Project::GetActive();
			return project ? project->GetSettings().Network : NetworkSettings();
		}

		bool IsFiniteVector(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		glm::vec3 ClampCoordinates(const glm::vec3& value)
		{
			return glm::clamp(value, glm::vec3(-NetworkMaxCoordinate), glm::vec3(NetworkMaxCoordinate));
		}

	}

	std::optional<uint32_t> NetworkSystem::EntityMapper::ToNetworkId(UUID entity) const
	{
		const auto it = m_System.m_NetworkIds.find(entity);
		if (it == m_System.m_NetworkIds.end())
			return std::nullopt;
		return it->second;
	}

	UUID NetworkSystem::EntityMapper::FromNetworkId(uint32_t networkId) const
	{
		const auto it = m_System.m_Entities.find(networkId);
		return it == m_System.m_Entities.end() ? UUID(0) : it->second.EntityID;
	}

	void NetworkSystem::Register()
	{
		SceneSystemRegistry::Register({ std::string(Name), SystemOrder, false, CreateNetworkSystem });
	}

	void NetworkSystem::Unregister()
	{
		SceneSystemRegistry::Unregister(Name);
	}

	NetworkSystem* NetworkSystem::Get(Scene& scene)
	{
		return dynamic_cast<NetworkSystem*>(scene.GetSystem(Name));
	}

	NetworkSystem::NetworkSystem(Scene& scene)
		: m_Scene(scene), m_Settings(ProjectNetworkSettings()), m_Mapper(*this)
	{
	}

	NetworkSystem::~NetworkSystem()
	{
		if (m_Session)
			m_Session->Stop(NetworkDisconnectReason::ServerShutdown, 0);
	}

	void NetworkSystem::SetSession(Scope<NetworkSession> session)
	{
		m_Session = std::move(session);
		m_SessionGeneration++;
	}

	std::optional<uint32_t> NetworkSystem::AllocateNetworkId()
	{
		return Melaphyre::AllocateNetworkId(m_NextNetworkId, m_Entities.size(), [this](uint32_t candidate) { return m_Entities.contains(candidate); });
	}

	bool NetworkSystem::HasLeftThisFrame(NetworkPeerId peer) const
	{
		return m_AnnouncedPeers.contains(peer) && !(m_Session && m_Session->IsPeerConnected(peer));
	}

	Result<void> NetworkSystem::SetSettings(const NetworkSettings& settings)
	{
		if (Result<void> valid = settings.Validate(); valid.IsError())
			return valid;
		m_Settings = settings;
		return {};
	}

	NetworkSessionSettings NetworkSystem::MakeSessionSettings(uint32_t maxClients) const
	{
		NetworkSessionSettings session;
		const Ref<Project>& project = Project::GetActive();
		const ProjectSettings defaults;
		session.GameName = project ? project->GetSettings().Name : defaults.Name;
		session.GameVersion = project ? project->GetSettings().Version : defaults.Version;
		session.MaxClients = maxClients;
		session.TickRate = m_Settings.TickRate;
		session.SendRate = m_Settings.SendRate;
		session.TimeoutSeconds = m_Settings.Timeout;
		session.MaxMessageSize = m_Settings.MaxMessageSize;
		session.MaxMessagesPerSecond = m_Settings.MaxMessagesPerSecond;
		return session;
	}

	void NetworkSystem::ResetState()
	{
		m_Entities.clear();
		m_NetworkIds.clear();
		m_UnboundSceneEntities.clear();
		m_WarnedPrefabs.clear();
		m_WarnedStates.clear();
		m_AnnouncedPeers.clear();
		m_Clock.Reset();
		m_TickAccumulator = 0.0;
		m_SendAccumulator = 0.0;
		m_Tick = 0;
		m_SnapshotSequence = 0;
		m_NextNetworkId = 1;
		m_TickedThisFrame = false;
	}

	Result<uint16_t> NetworkSystem::StartServer(const std::string& address, uint16_t port, uint32_t maxClients, bool host)
	{
		if (m_Stopping || !m_Scene.IsRunning())
			return Error("the scene is not running");
		if (m_Session && !m_Session->IsOffline())
			return Error("the network is already running as a {}", GetStateName());
		if (maxClients < 1 || maxClients > NetworkSettings::MaxClientsLimit)
			return Error("the number of clients must be 1 to {} (got {})", NetworkSettings::MaxClientsLimit, maxClients);
		if (!NetworkSettings::IsIPv4Address(address))
			return Error("'{}' is not an IPv4 address (0.0.0.0 listens on every network, 127.0.0.1 on this machine only)", address);
		ResetState();
		SetSession(CreateScope<NetworkSession>(m_TransportFactory ? m_TransportFactory() : CreateUdpTransport()));
		m_Session->SetEntityMapper(&m_Mapper);
		Result<uint16_t> bound = m_Session->StartServer(address, port, MakeSessionSettings(maxClients), host);
		if (bound.IsError())
		{
			SetSession(nullptr);
			return Error(bound.GetError());
		}
		m_LastDisconnect = NetworkDisconnectReason::None;
		// Networked entities the scene already holds exist on every side: they are bound by their UUID.
		for (Entity entity : m_Scene.GetEntitiesInHierarchyOrder())
		{
			NetworkIdentityComponent* identity = entity.TryGetComponent<NetworkIdentityComponent>();
			const std::optional<uint32_t> networkId = identity ? AllocateNetworkId() : std::nullopt;
			if (identity && networkId)
			{
				identity->NetworkId = Register(entity, *networkId, 0);
				identity->Owner = ServerPeerId;
			}
		}
		return bound;
	}

	Result<void> NetworkSystem::Connect(const std::string& address, uint16_t port)
	{
		if (m_Stopping || !m_Scene.IsRunning())
			return Error("the scene is not running");
		if (m_Session && !m_Session->IsOffline())
			return Error("the network is already running as a {}", GetStateName());
		if (address.empty())
			return Error("the server address is empty");
		if (port == 0)
			return Error("cannot connect to port 0");
		ResetState();
		SetSession(CreateScope<NetworkSession>(m_TransportFactory ? m_TransportFactory() : CreateUdpTransport()));
		m_Session->SetEntityMapper(&m_Mapper);
		if (Result<void> connecting = m_Session->Connect(address, port, MakeSessionSettings(1)); connecting.IsError())
		{
			SetSession(nullptr);
			return connecting;
		}
		m_LastDisconnect = NetworkDisconnectReason::None;
		m_EverConnected = false;
		// The server binds the networked entities of the scene; those it does not are gone on its side.
		for (Entity entity : m_Scene.GetEntitiesInHierarchyOrder())
		{
			if (entity.HasComponent<NetworkIdentityComponent>())
				m_UnboundSceneEntities.insert(entity.GetUUID());
		}
		return {};
	}

	void NetworkSystem::EndSession(NetworkDisconnectReason reason)
	{
		const bool client = m_Session && m_Session->GetRole() == NetworkRole::Client;
		if (m_Session && !m_Session->IsOffline())
			m_Session->Stop(client ? NetworkDisconnectReason::Disconnected : NetworkDisconnectReason::ServerShutdown);
		m_LastDisconnect = reason;
		// A client's copies of the server's entities go with the connection; the scene's own entities stay,
		// no longer networked. A server keeps its entities.
		for (auto& [id, networked] : m_Entities)
		{
			Entity entity(networked.Handle, &m_Scene);
			if (!m_Scene.IsValid(entity))
				continue;
			if (client && networked.Prefab != 0)
				m_Scene.DestroyEntity(entity);
			else if (NetworkIdentityComponent* identity = entity.TryGetComponent<NetworkIdentityComponent>())
				*identity = NetworkIdentityComponent{ 0, 0, identity->DestroyWithOwner, identity->ReplicateActive };
		}
		ResetState();
	}

	void NetworkSystem::Disconnect()
	{
		if (!m_Session || m_Session->IsOffline())
			return;
		EndSession(NetworkDisconnectReason::Disconnected);
		SetSession(nullptr);
	}

	Result<void> NetworkSystem::Kick(NetworkPeerId peer)
	{
		if (!m_Session)
			return Error("the network is not running");
		// Already gone (it left earlier in this frame's events): nothing to do.
		if (HasLeftThisFrame(peer))
			return {};
		return m_Session->Kick(peer);
	}

	Result<void> NetworkSystem::Send(NetworkPeerId peer, std::string_view name, const Value& data, bool reliable)
	{
		if (!m_Session)
			return Error("the network is not running");
		// A handler answering a message from a client that left in the same frame (or that the server
		// dropped right after it): the answer has nobody to go to, which is not the handler's fault.
		if (HasLeftThisFrame(peer))
		{
			MP_CORE_INFO("Network: '{}' for peer {} was dropped: it left", name, peer);
			return {};
		}
		return m_Session->Send(peer, UserMessage{ 0, std::string(name), data }, reliable);
	}

	Result<void> NetworkSystem::Broadcast(std::string_view name, const Value& data, bool reliable)
	{
		if (!m_Session)
			return Error("the network is not running");
		return m_Session->Broadcast(UserMessage{ 0, std::string(name), data }, reliable);
	}

	Entity NetworkSystem::GetNetworked(Entity entity, std::string_view operation, std::string& error) const
	{
		if (!m_Scene.IsValid(entity))
		{
			error = fmt::format("{}: the entity does not exist", operation);
			return {};
		}
		const NetworkIdentityComponent* identity = entity.TryGetComponent<NetworkIdentityComponent>();
		if (!identity || identity->NetworkId == 0 || !m_Entities.contains(identity->NetworkId))
		{
			error = fmt::format("{}: '{}' is not networked (spawn it with Network.Spawn, or place it in the scene before the server starts)", operation, entity.GetName());
			return {};
		}
		return entity;
	}

	Result<void> NetworkSystem::SendEntityMessage(Entity entity, NetworkEntityMessageTarget target, std::string_view name, const Value& data, bool reliable)
	{
		if (!m_Session || m_Session->IsOffline())
		{
			// A client whose server left earlier in this frame's events: nobody to send to.
			if (HasLeftThisFrame(ServerPeerId))
				return {};
			return Error("the network is not running");
		}
		std::string error;
		Entity networked = GetNetworked(entity, "NetworkIdentity", error);
		if (!networked)
			return Error(error);
		const NetworkIdentityComponent& identity = networked.GetComponent<NetworkIdentityComponent>();
		UserMessage message{ identity.NetworkId, std::string(name), data };
		switch (target)
		{
			case NetworkEntityMessageTarget::Server:
			{
				if (!IsClient())
					return Error("SendToServer: only clients send to the server (this side is a {})", GetStateName());
				const std::optional<NetworkPeerId> local = m_Session->GetLocalPeer();
				if (!local || identity.Owner != *local)
					return Error("SendToServer: '{}' belongs to peer {}; only its owner speaks for it", networked.GetName(), identity.Owner);
				return m_Session->Send(ServerPeerId, message, reliable);
			}
			case NetworkEntityMessageTarget::Clients:
				if (!IsServer())
					return Error("SendToClients: only the server sends to clients (this side is a {})", GetStateName());
				return m_Session->Broadcast(message, reliable);
			case NetworkEntityMessageTarget::Owner:
				if (!IsServer())
					return Error("SendToOwner: only the server sends to an owner (this side is a {})", GetStateName());
				if (identity.Owner == ServerPeerId && !IsHost())
					return Error("SendToOwner: '{}' belongs to the server itself", networked.GetName());
				if (HasLeftThisFrame(identity.Owner))
					return {};
				return m_Session->Send(identity.Owner, message, reliable);
		}
		return Error("unknown message target");
	}

	Result<Entity> NetworkSystem::Spawn(const Prefab& prefab, AssetHandle prefabHandle, std::optional<glm::vec3> position, std::optional<glm::quat> rotation, NetworkPeerId owner)
	{
		if (!IsServer())
			return Error("only a server spawns networked entities (this side is {})", GetStateName());
		// A peer that left during this frame's events may still be given an entity: its pending departure
		// destroys it or hands it to the server, like everything else it owned.
		if (owner != ServerPeerId && !m_Session->IsPeerConnected(owner) && !HasLeftThisFrame(owner))
			return Error("peer {} is not connected", owner);
		const Entity source = prefab.GetRootEntity();
		if (!source || !source.HasComponent<NetworkIdentityComponent>())
			return Error("the root of prefab {} has no NetworkIdentity component", prefabHandle);
		const uint64_t generation = m_SessionGeneration;
		Entity entity = m_Scene.Instantiate(prefab, position, rotation);
		if (!entity)
			return Error("prefab {} could not be instantiated (see the log)", prefabHandle);
		// Its scripts ran (OnCreate, OnEnable): they may have ended the session or removed the identity.
		NetworkIdentityComponent* identity = m_Scene.IsValid(entity) ? entity.TryGetComponent<NetworkIdentityComponent>() : nullptr;
		const std::optional<uint32_t> networkId = identity && m_SessionGeneration == generation && IsServer() ? AllocateNetworkId() : std::nullopt;
		if (!networkId)
		{
			if (m_Scene.IsValid(entity))
				m_Scene.DestroyEntity(entity);
			if (m_SessionGeneration != generation || !IsServer())
				return Error("the session ended while prefab {} was being spawned (by one of its scripts?)", prefabHandle);
			if (!identity)
				return Error("the NetworkIdentity of prefab {} was removed while it was created (by one of its scripts?)", prefabHandle);
			return Error("no network ID is free");
		}
		identity->NetworkId = Register(entity, *networkId, prefabHandle);
		identity->Owner = owner;
		m_Session->BroadcastSpawn(SpawnMessage{ identity->NetworkId, prefabHandle, owner, CaptureState(entity, true) });
		return entity;
	}

	Result<void> NetworkSystem::SetOwner(Entity entity, NetworkPeerId owner)
	{
		if (!IsServer())
			return Error("SetOwner: only the server gives entities to peers (this side is {})", GetStateName());
		std::string error;
		Entity networked = GetNetworked(entity, "SetOwner", error);
		if (!networked)
			return Error(error);
		if (owner != ServerPeerId && !m_Session->IsPeerConnected(owner) && !HasLeftThisFrame(owner))
			return Error("SetOwner: peer {} is not connected", owner);
		NetworkIdentityComponent& identity = networked.GetComponent<NetworkIdentityComponent>();
		identity.Owner = owner;
		m_Session->BroadcastOwner(OwnerMessage{ identity.NetworkId, owner });
		return {};
	}

	bool NetworkSystem::IsOwner(Entity entity) const
	{
		if (!m_Session || !m_Scene.IsValid(entity))
			return false;
		const NetworkIdentityComponent* identity = entity.TryGetComponent<NetworkIdentityComponent>();
		const std::optional<NetworkPeerId> local = m_Session->GetLocalPeer();
		return identity && identity->NetworkId != 0 && local && identity->Owner == *local;
	}

	NetworkRole NetworkSystem::GetRole() const
	{
		return m_Session ? m_Session->GetRole() : NetworkRole::Offline;
	}

	std::string_view NetworkSystem::GetStateName() const
	{
		const NetworkRole role = GetRole();
		if (role == NetworkRole::Client && !m_Session->IsConnected())
			return "Connecting";
		return NetworkRoleName(role);
	}

	bool NetworkSystem::IsServer() const
	{
		return m_Session && m_Session->IsServer();
	}

	bool NetworkSystem::IsClient() const
	{
		return m_Session && m_Session->IsClient();
	}

	bool NetworkSystem::IsConnected() const
	{
		return m_Session && m_Session->IsConnected();
	}

	std::optional<NetworkPeerId> NetworkSystem::GetLocalPeer() const
	{
		return m_Session ? m_Session->GetLocalPeer() : std::nullopt;
	}

	uint16_t NetworkSystem::GetPort() const
	{
		return m_Session ? m_Session->GetPort() : 0;
	}

	std::vector<NetworkPeerId> NetworkSystem::GetPeers() const
	{
		return m_Session ? m_Session->GetPeers() : std::vector<NetworkPeerId>();
	}

	std::optional<NetworkPeerStats> NetworkSystem::GetStats(NetworkPeerId peer) const
	{
		return m_Session ? m_Session->GetStats(peer) : std::nullopt;
	}

	Entity NetworkSystem::FindEntity(uint32_t networkId) const
	{
		const auto it = m_Entities.find(networkId);
		if (it == m_Entities.end())
			return {};
		Entity entity(it->second.Handle, &m_Scene);
		return m_Scene.IsValid(entity) ? entity : Entity();
	}

	void NetworkSystem::AddEventHandler(INetworkEventHandler& handler)
	{
		if (std::find(m_Handlers.begin(), m_Handlers.end(), &handler) == m_Handlers.end())
			m_Handlers.push_back(&handler);
	}

	void NetworkSystem::RemoveEventHandler(INetworkEventHandler& handler)
	{
		std::erase(m_Handlers, &handler);
	}

	template<typename Function>
	void NetworkSystem::Deliver(Function&& function)
	{
		const std::vector<INetworkEventHandler*> handlers = m_Handlers;
		for (INetworkEventHandler* handler : handlers)
		{
			// A handler removed by an earlier one hears nothing more.
			if (std::find(m_Handlers.begin(), m_Handlers.end(), handler) != m_Handlers.end())
				function(*handler);
		}
	}

	uint32_t NetworkSystem::Register(Entity entity, uint32_t networkId, AssetHandle prefab)
	{
		NetworkedEntity networked;
		networked.Handle = entity.GetHandle();
		networked.EntityID = entity.GetUUID();
		networked.Prefab = prefab;
		m_Entities[networkId] = std::move(networked);
		m_NetworkIds[entity.GetUUID()] = networkId;
		return networkId;
	}

	void NetworkSystem::Unregister(uint32_t networkId)
	{
		const auto it = m_Entities.find(networkId);
		if (it == m_Entities.end())
			return;
		m_NetworkIds.erase(it->second.EntityID);
		m_Entities.erase(it);
	}

	NetworkTransformState NetworkSystem::CaptureState(Entity entity, bool everything) const
	{
		NetworkTransformState state;
		const TransformComponent& transform = entity.GetTransform();
		const NetworkTransformComponent* sync = entity.TryGetComponent<NetworkTransformComponent>();
		bool finite = true;
		if (everything || (sync && sync->SyncPosition))
		{
			if (IsFiniteVector(transform.Translation))
			{
				state.Mask |= NetworkTransformState::HasPosition;
				state.Position = ClampCoordinates(transform.Translation);
			}
			finite = finite && IsFiniteVector(transform.Translation);
		}
		if (everything || (sync && sync->SyncRotation))
		{
			// The encoder sends a rotation that is not finite as the identity.
			state.Mask |= NetworkTransformState::HasRotation;
			state.Rotation = transform.Rotation;
		}
		if (everything || (sync && sync->SyncScale))
		{
			if (IsFiniteVector(transform.Scale))
			{
				state.Mask |= NetworkTransformState::HasScale;
				state.Scale = ClampCoordinates(transform.Scale);
			}
			finite = finite && IsFiniteVector(transform.Scale);
		}
		// Clients refuse such values as malformed: they keep the last good ones instead.
		if (!finite && m_WarnedStates.insert(entity.GetUUID()).second)
			MP_CORE_WARN("Network: '{}' has a position or scale that is not finite; it is not sent until it is", entity.GetName());
		const NetworkIdentityComponent* identity = entity.TryGetComponent<NetworkIdentityComponent>();
		if (identity && identity->ReplicateActive)
		{
			state.Mask |= NetworkTransformState::HasActive;
			if (entity.IsActive())
				state.Mask |= NetworkTransformState::ActiveValue;
		}
		return state;
	}

	void NetworkSystem::ApplyState(Entity entity, const NetworkTransformState& state)
	{
		TransformComponent& transform = entity.GetTransform();
		if (state.Has(NetworkTransformState::HasPosition))
			transform.Translation = state.Position;
		if (state.Has(NetworkTransformState::HasRotation))
			transform.SetRotation(state.Rotation);
		if (state.Has(NetworkTransformState::HasScale))
			transform.Scale = state.Scale;
		if (state.Has(NetworkTransformState::HasActive) && entity.IsActive() != state.IsActive())
			entity.SetActive(state.IsActive());
	}

	void NetworkSystem::MakeKinematic(Entity entity)
	{
		// The server moves replicated bodies: a client's physics must not fight the snapshots.
		const ComponentInfo* rigidbody = ComponentRegistry::Find("Rigidbody");
		if (!rigidbody || !rigidbody->Has(m_Scene.GetRegistry(), entity.GetHandle()))
			return;
		if (const FieldInfo* kinematic = rigidbody->FindField("IsKinematic"))
		{
			if (Result<void> set = m_Scene.SetComponentField(entity, *rigidbody, *kinematic, Value::Bool(true)); set.IsError())
				MP_CORE_WARN("Network: '{}' could not be made kinematic: {}", entity.GetName(), set.GetError());
		}
	}

	void NetworkSystem::OnRuntimeStop()
	{
		m_Stopping = true;
		if (m_Session && !m_Session->IsOffline())
		{
			const bool client = m_Session->GetRole() == NetworkRole::Client;
			m_Session->Stop(client ? NetworkDisconnectReason::Disconnected : NetworkDisconnectReason::ServerShutdown);
		}
		SetSession(nullptr);
		ResetState();
	}

	void NetworkSystem::OnBeginFrame([[maybe_unused]] Timestep timestep)
	{
		m_TickedThisFrame = false;
		if (!m_Session || m_Session->IsOffline())
			return;
		const double rate = static_cast<double>(m_Settings.TickRate);
		m_TickAccumulator += std::max(0.0f, m_Scene.GetLastUnscaledDeltaTime());
		uint32_t ticks = static_cast<uint32_t>(std::floor(m_TickAccumulator * rate + TickTolerance));
		if (ticks > MaxTicksPerFrame)
		{
			// A long frame (a stall, a debugger): drop the backlog rather than catch up in a burst.
			ticks = MaxTicksPerFrame;
			m_TickAccumulator = 0.0;
		}
		else
		{
			m_TickAccumulator = std::max(0.0, m_TickAccumulator - static_cast<double>(ticks) / rate);
		}
		if (ticks > 0)
		{
			m_Tick += ticks;
			m_SendAccumulator += static_cast<double>(ticks) * static_cast<double>(m_Settings.SendRate) / rate;
			m_TickedThisFrame = true;
			Tick();
		}
		if (m_Session && m_Session->GetRole() == NetworkRole::Client)
			Interpolate();
	}

	void NetworkSystem::OnPostUpdate([[maybe_unused]] Timestep timestep)
	{
		if (!m_TickedThisFrame || !m_Session || m_Session->IsOffline())
			return;
		if (IsServer() && m_SendAccumulator >= 1.0)
		{
			m_SendAccumulator -= std::floor(m_SendAccumulator);
			SendSnapshot();
		}
		m_Session->Flush();
	}

	void NetworkSystem::KeepAlive()
	{
		if (m_Session)
			m_Session->KeepAlive();
	}

	void NetworkSystem::Tick()
	{
		if (IsServer())
			m_Session->SetTick(m_Tick);
		// Real time, not game time: the peers' handshake deadlines and message rates are real seconds even
		// when the editor steps frames back to back (play.wait), faster than another process can answer.
		const double now = m_SessionClock ? m_SessionClock() : Platform::GetTime();
		std::vector<NetworkSessionEvent> events = m_Session->Update(now, m_PollWait);
		const uint64_t generation = m_SessionGeneration;
		for (NetworkSessionEvent& event : events)
		{
			// A handler may have ended (or replaced) the session: what is left belongs to the old one.
			if (m_SessionGeneration != generation || !m_Session)
				return;
			HandleEvent(event);
		}
	}

	void NetworkSystem::HandleEvent(NetworkSessionEvent& event)
	{
		switch (event.Type)
		{
			case NetworkSessionEventType::PeerConnected:
				if (IsServer())
				{
					if (event.Peer != ServerPeerId)
						HandleJoin(event.Peer);
				}
				else
				{
					HandleReady();
				}
				// A peer dropped later in the same batch (a valid Hello followed by garbage) never joined:
				// the handlers hear neither its arrival nor its departure.
				if (!m_Session->IsPeerConnected(event.Peer))
					return;
				m_AnnouncedPeers.insert(event.Peer);
				Deliver([&](INetworkEventHandler& handler) { handler.OnPeerConnected(event.Peer); });
				return;
			case NetworkSessionEventType::PeerDisconnected: return HandleLeave(event.Peer, event.Reason);
			case NetworkSessionEventType::Message: return HandleMessage(event);
			case NetworkSessionEventType::Welcome: m_Clock.Reset(); return;
			case NetworkSessionEventType::Spawn: return HandleSpawn(event.Spawn);
			case NetworkSessionEventType::Bind: return HandleBind(event.Bind);
			case NetworkSessionEventType::Despawn: return HandleDespawn(event.Owner.NetworkId);
			case NetworkSessionEventType::Owner: return HandleOwner(event.Owner);
			case NetworkSessionEventType::Snapshot: return HandleSnapshot(event.Snapshot);
		}
	}

	void NetworkSystem::HandleJoin(NetworkPeerId peer)
	{
		// The world as it is now, then Ready: the client knows every entity before any message mentions one.
		for (const auto& [id, networked] : m_Entities)
		{
			Entity entity(networked.Handle, &m_Scene);
			if (!m_Scene.IsValid(entity) || m_Scene.IsPendingDestroy(entity))
				continue;
			const NetworkPeerId owner = entity.GetComponent<NetworkIdentityComponent>().Owner;
			if (networked.Prefab != 0)
				m_Session->SendSpawn(peer, SpawnMessage{ id, networked.Prefab, owner, CaptureState(entity, true) });
			else
				m_Session->SendBind(peer, BindMessage{ id, networked.EntityID, owner, CaptureState(entity, true) });
		}
		m_Session->CompleteJoin(peer);
	}

	void NetworkSystem::HandleLeave(NetworkPeerId peer, NetworkDisconnectReason reason)
	{
		// Clients always hear why their connection ended (also an attempt that never completed); a server's
		// handlers hear only about clients they heard join.
		const bool announced = m_AnnouncedPeers.erase(peer) > 0;
		if (IsServer())
		{
			// What the peer owned is destroyed with it, or goes back to the server.
			std::vector<uint32_t> owned;
			for (const auto& [id, networked] : m_Entities)
			{
				Entity entity(networked.Handle, &m_Scene);
				if (m_Scene.IsValid(entity) && entity.GetComponent<NetworkIdentityComponent>().Owner == peer)
					owned.push_back(id);
			}
			for (uint32_t id : owned)
			{
				Entity entity = FindEntity(id);
				NetworkIdentityComponent* identity = entity ? entity.TryGetComponent<NetworkIdentityComponent>() : nullptr;
				if (!identity)
					continue;
				if (identity->DestroyWithOwner)
				{
					m_Scene.DestroyEntity(entity);
				}
				else
				{
					identity->Owner = ServerPeerId;
					m_Session->BroadcastOwner(OwnerMessage{ id, ServerPeerId });
				}
			}
			if (!announced)
				return;
		}
		else
		{
			// The client's session is over: its copies go, then the scripts hear why.
			EndSession(reason);
			SetSession(nullptr);
		}
		Deliver([&](INetworkEventHandler& handler) { handler.OnPeerDisconnected(peer, reason); });
	}

	void NetworkSystem::HandleMessage(NetworkSessionEvent& event)
	{
		entt::entity target = entt::null;
		if (event.Message.Target != 0)
		{
			Entity entity = FindEntity(event.Message.Target);
			// Destroyed while the message travelled (or never existed): nobody to tell.
			if (!entity)
				return;
			// Remote clients speak only for what they own; the host's own deliveries are its own.
			const NetworkPeerId owner = entity.GetComponent<NetworkIdentityComponent>().Owner;
			if (IsServer() && event.Peer != ServerPeerId && owner != event.Peer)
			{
				const std::optional<NetworkPeerStats> stats = m_Session->GetStats(event.Peer);
				if (stats && stats->Rejected == 0)
					MP_CORE_WARN("Network: client {} sent '{}' for '{}', which peer {} owns; dropped (further ones are counted in its statistics)", event.Peer, event.Message.Name, entity.GetName(), owner);
				m_Session->RecordRejected(event.Peer);
				return;
			}
			target = entity.GetHandle();
		}
		Deliver([&](INetworkEventHandler& handler) { handler.OnNetworkMessage(event.Peer, event.Message.Name, event.Message.Data, target); });
	}

	void NetworkSystem::HandleSpawn(const SpawnMessage& spawn)
	{
		if (m_Entities.contains(spawn.NetworkId))
		{
			MP_CORE_WARN("Network: the server spawned network ID {} twice; ignored", spawn.NetworkId);
			return;
		}
		Ref<Prefab> prefab = AssetManager::GetAssetType(spawn.Prefab) == AssetType::Prefab ? AssetManager::GetAsset<Prefab>(spawn.Prefab) : nullptr;
		const Entity source = prefab ? prefab->GetRootEntity() : Entity();
		if (!source || !source.HasComponent<NetworkIdentityComponent>())
		{
			if (m_WarnedPrefabs.insert(spawn.Prefab).second)
				MP_CORE_WARN("Network: the server spawned prefab {}, which this game does not have as a networked prefab (another version of the game?); its entities are ignored", spawn.Prefab);
			return;
		}
		const std::optional<glm::vec3> position = spawn.Transform.Has(NetworkTransformState::HasPosition) ? std::optional<glm::vec3>(spawn.Transform.Position) : std::nullopt;
		const std::optional<glm::quat> rotation = spawn.Transform.Has(NetworkTransformState::HasRotation) ? std::optional<glm::quat>(spawn.Transform.Rotation) : std::nullopt;
		const uint64_t generation = m_SessionGeneration;
		Entity entity = m_Scene.Instantiate(*prefab, position, rotation);
		if (!entity)
			return;
		// Its scripts ran (OnCreate, OnEnable): they may have ended the session or removed the identity.
		NetworkIdentityComponent* identity = m_Scene.IsValid(entity) ? entity.TryGetComponent<NetworkIdentityComponent>() : nullptr;
		if (!identity || m_SessionGeneration != generation || m_Entities.contains(spawn.NetworkId))
		{
			if (m_Scene.IsValid(entity))
				m_Scene.DestroyEntity(entity);
			if (!identity && m_SessionGeneration == generation)
				MP_CORE_WARN("Network: a script removed the NetworkIdentity of '{}' while it was spawned; the copy is destroyed", entity.GetName());
			return;
		}
		identity->NetworkId = Register(entity, spawn.NetworkId, spawn.Prefab);
		identity->Owner = spawn.Owner;
		ApplyState(entity, spawn.Transform);
		MakeKinematic(entity);
	}

	void NetworkSystem::HandleBind(const BindMessage& bind)
	{
		Entity entity = m_Scene.GetEntityByUUID(bind.Entity);
		if (!entity || !entity.HasComponent<NetworkIdentityComponent>() || m_NetworkIds.contains(bind.Entity) || m_Entities.contains(bind.NetworkId))
		{
			MP_CORE_WARN("Network: the server bound entity {} (network ID {}), which this scene does not have as a networked entity (another version of the scene?); ignored", bind.Entity, bind.NetworkId);
			return;
		}
		NetworkIdentityComponent& identity = entity.GetComponent<NetworkIdentityComponent>();
		identity.NetworkId = Register(entity, bind.NetworkId, 0);
		identity.Owner = bind.Owner;
		m_UnboundSceneEntities.erase(bind.Entity);
		ApplyState(entity, bind.Transform);
		MakeKinematic(entity);
	}

	void NetworkSystem::HandleDespawn(uint32_t networkId)
	{
		Entity entity = FindEntity(networkId);
		Unregister(networkId);
		if (entity)
			m_Scene.DestroyEntity(entity);
	}

	void NetworkSystem::HandleOwner(const OwnerMessage& owner)
	{
		if (Entity entity = FindEntity(owner.NetworkId))
			entity.GetComponent<NetworkIdentityComponent>().Owner = owner.Owner;
	}

	void NetworkSystem::HandleSnapshot(const SnapshotMessage& snapshot)
	{
		const double serverTime = static_cast<double>(snapshot.Tick) / static_cast<double>(m_Session->GetTickRate());
		m_Clock.OnServerTime(serverTime, m_Scene.GetUnscaledTime());
		const uint64_t generation = m_SessionGeneration;
		for (const SnapshotEntry& entry : snapshot.Entries)
		{
			auto it = m_Entities.find(entry.NetworkId);
			if (it == m_Entities.end())
				continue;
			Entity entity(it->second.Handle, &m_Scene);
			if (!m_Scene.IsValid(entity))
				continue;
			if (entry.State.Has(NetworkTransformState::HasActive) && entity.IsActive() != entry.State.IsActive())
			{
				entity.SetActive(entry.State.IsActive());
				// OnEnable/OnDisable ran: the session may be over and the entity no longer networked.
				if (m_SessionGeneration != generation)
					return;
				it = m_Entities.find(entry.NetworkId);
				if (it == m_Entities.end() || !m_Scene.IsValid(entity))
					continue;
			}
			if ((entry.State.Mask & TransformBits) != 0 && entity.HasComponent<NetworkTransformComponent>())
				it->second.Samples.Push(TransformSample{ serverTime, entry.State.Position, entry.State.Rotation, entry.State.Scale, entry.State.Mask });
		}
	}

	void NetworkSystem::HandleReady()
	{
		m_EverConnected = true;
		// Scene-placed networked entities the server did not bind are gone on its side.
		for (UUID id : m_UnboundSceneEntities)
		{
			if (Entity entity = m_Scene.GetEntityByUUID(id))
				m_Scene.DestroyEntity(entity);
		}
		m_UnboundSceneEntities.clear();
	}

	void NetworkSystem::Interpolate()
	{
		if (!m_Clock.HasTime())
			return;
		const double renderTime = m_Clock.GetServerTime(m_Scene.GetUnscaledTime()) - static_cast<double>(m_Settings.InterpolationDelay);
		for (auto& [id, networked] : m_Entities)
		{
			Entity entity(networked.Handle, &m_Scene);
			if (!m_Scene.IsValid(entity))
				continue;
			const NetworkTransformComponent* sync = entity.TryGetComponent<NetworkTransformComponent>();
			if (!sync)
				continue;
			const std::optional<TransformSample> sample = sync->Interpolate ? networked.Samples.Sample(renderTime) : networked.Samples.GetNewest();
			if (!sample)
				continue;
			TransformComponent& transform = entity.GetTransform();
			if (sample->Mask & NetworkTransformState::HasPosition)
				transform.Translation = sample->Position;
			if (sample->Mask & NetworkTransformState::HasRotation)
				transform.SetRotation(sample->Rotation);
			if (sample->Mask & NetworkTransformState::HasScale)
				transform.Scale = sample->Scale;
		}
	}

	void NetworkSystem::SendSnapshot()
	{
		m_SnapshotSequence++;
		// Unchanged entities are refreshed about once a second, spread over the snapshots by ID.
		const uint32_t refresh = std::max(1u, m_Settings.SendRate);
		std::vector<SnapshotEntry> entries;
		for (auto& [id, networked] : m_Entities)
		{
			Entity entity(networked.Handle, &m_Scene);
			if (!m_Scene.IsValid(entity))
				continue;
			const NetworkTransformState state = CaptureState(entity, false);
			if (state.Mask == 0)
				continue;
			if (!networked.HasSent || !SameState(state, networked.LastSent))
			{
				networked.ChangedAt = m_SnapshotSequence;
				networked.LastSent = state;
				networked.HasSent = true;
			}
			const bool recent = m_SnapshotSequence - networked.ChangedAt < RedundantSnapshots;
			const bool refreshDue = (m_SnapshotSequence + id) % refresh == 0;
			if (recent || refreshDue)
				entries.push_back(SnapshotEntry{ id, state });
		}
		if (!entries.empty())
			m_Session->BroadcastSnapshot(EncodeSnapshotPackets(m_Tick, entries));
	}

	void NetworkSystem::OnEntityDestroyed(Entity entity)
	{
		if (!entity.HasComponent<NetworkIdentityComponent>())
			return;
		m_UnboundSceneEntities.erase(entity.GetUUID());
		const auto it = m_NetworkIds.find(entity.GetUUID());
		if (it == m_NetworkIds.end())
			return;
		const uint32_t networkId = it->second;
		Unregister(networkId);
		if (IsServer())
			m_Session->BroadcastDespawn(networkId);
	}

	void NetworkSystem::OnComponentRemoved(Entity entity, const ComponentInfo& component)
	{
		if (&component == ComponentRegistry::Find<NetworkIdentityComponent>())
			OnEntityDestroyed(entity);
	}

}
