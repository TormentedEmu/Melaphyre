#include "mppch.h"
#include "NavigationSystem.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <DetourCommon.h>
#include <DetourCrowd.h>
#include <DetourNavMeshQuery.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Melaphyre {

	namespace {

		constexpr float ArrivalDistance = 0.05f;
		constexpr float Infinity = std::numeric_limits<float>::infinity();

		Scope<ISceneSystem> CreateNavigationSystem(Scene& scene)
		{
			return CreateScope<NavigationSystem>(scene);
		}

		dtCrowdAgentParams MakeParameters(const NavMeshAgentComponent& agent, float maxRadius)
		{
			dtCrowdAgentParams parameters{};
			// The crowd's proximity grid and placement boxes are sized for its largest radius: a larger agent
			// would scan thousands of grid cells a frame (collisionQueryRange is 12 x the radius).
			parameters.radius = std::clamp(std::isfinite(agent.Radius) ? agent.Radius : 0.5f, 0.05f, std::max(0.05f, maxRadius));
			parameters.height = std::max(0.1f, std::isfinite(agent.Height) ? agent.Height : 2.0f);
			parameters.maxAcceleration = std::max(0.0f, std::isfinite(agent.Acceleration) ? agent.Acceleration : 0.0f);
			parameters.maxSpeed = std::max(0.0f, std::isfinite(agent.Speed) ? agent.Speed : 0.0f);
			parameters.collisionQueryRange = parameters.radius * 12.0f;
			parameters.pathOptimizationRange = parameters.radius * 30.0f;
			parameters.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS | DT_CROWD_OPTIMIZE_TOPO;
			if (agent.ObstacleAvoidance)
				parameters.updateFlags |= DT_CROWD_OBSTACLE_AVOIDANCE | DT_CROWD_SEPARATION;
			parameters.obstacleAvoidanceType = static_cast<unsigned char>(std::clamp(agent.AvoidanceQuality, 0, 3));
			parameters.separationWeight = 2.0f;
			parameters.queryFilterType = 0;
			return parameters;
		}

		glm::vec3 GetWorldPosition(Scene& scene, Entity entity)
		{
			return glm::vec3(scene.GetWorldTransform(entity)[3]);
		}

		void SetWorldPosition(Scene& scene, Entity entity, const glm::vec3& position)
		{
			TransformComponent& transform = entity.GetComponent<TransformComponent>();
			const Entity parent = entity.GetParent();
			if (!parent)
			{
				transform.Translation = position;
				return;
			}
			// A parent scaled to zero (or not finite) has no inverse: the agent keeps its local position
			// instead of becoming NaN.
			const glm::mat4& parentWorld = scene.GetWorldTransform(parent);
			const float determinant = glm::determinant(glm::mat3(parentWorld));
			if (!std::isfinite(determinant) || std::abs(determinant) < 1.0e-12f)
				return;
			const glm::vec3 local(glm::inverse(parentWorld) * glm::vec4(position, 1.0f));
			if (Math::IsFinite(local))
				transform.Translation = local;
		}

		float WrapAngle(float radians)
		{
			while (radians > glm::pi<float>())
				radians -= glm::two_pi<float>();
			while (radians < -glm::pi<float>())
				radians += glm::two_pi<float>();
			return radians;
		}

		// Turns the entity about +Y towards its horizontal velocity (the engine's forward is -Z).
		void TurnTowards(Scene& scene, Entity entity, const glm::vec3& velocity, float degreesPerSecond, float deltaTime)
		{
			const glm::vec2 flat(velocity.x, velocity.z);
			if (glm::dot(flat, flat) < 1.0e-4f)
				return;
			glm::vec3 position;
			glm::quat rotation;
			glm::vec3 scale;
			if (!Math::DecomposeTransform(scene.GetWorldTransform(entity), position, rotation, scale))
				return;
			const glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, -1.0f);
			const float current = std::atan2(-forward.x, -forward.z);
			const float target = std::atan2(-velocity.x, -velocity.z);
			const float step = glm::radians(std::max(0.0f, degreesPerSecond)) * deltaTime;
			const float yaw = current + std::clamp(WrapAngle(target - current), -step, step);
			glm::quat world = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
			if (const Entity parent = entity.GetParent())
			{
				glm::vec3 parentPosition;
				glm::quat parentRotation;
				glm::vec3 parentScale;
				if (Math::DecomposeTransform(scene.GetWorldTransform(parent), parentPosition, parentRotation, parentScale))
					world = glm::inverse(parentRotation) * world;
			}
			entity.GetComponent<TransformComponent>().SetRotation(glm::normalize(world));
		}

	}

	void NavigationSystem::Register()
	{
		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(Name);
		descriptor.Order = Order;
		descriptor.RunsInSimulation = false;
		descriptor.Create = CreateNavigationSystem;
		SceneSystemRegistry::Register(std::move(descriptor));
	}

	void NavigationSystem::Unregister()
	{
		SceneSystemRegistry::Unregister(Name);
	}

	NavigationSystem* NavigationSystem::Get(Scene& scene)
	{
		return scene.GetSystem<NavigationSystem>();
	}

	NavigationSystem::NavigationSystem(Scene& scene)
		: m_Scene(scene)
	{
	}

	NavigationSystem::~NavigationSystem()
	{
		OnRuntimeStop();
	}

	void NavigationSystem::OnRuntimeStart()
	{
		EnsureNavMesh();
	}

	void NavigationSystem::OnRuntimeStop()
	{
		DropNavMesh();
		m_Agents.clear();
		m_LookedForNavMesh = false;
	}

	void NavigationSystem::DropNavMesh()
	{
		for (auto& [id, state] : m_Agents)
			state.CrowdIndex = -1;
		dtFreeCrowd(m_Crowd);
		m_Crowd = nullptr;
		m_Query.reset();
		m_Data.reset();
	}

	uint64_t NavigationSystem::ComputeSurfaceSignature() const
	{
		uint64_t signature = 0x9E3779B97F4A7C15ull;
		const entt::registry& registry = m_Scene.GetRegistry();
		const AssetManagerBase& assets = AssetManager::GetActive();
		for (entt::entity entity : registry.view<NavMeshSurfaceComponent>())
		{
			const AssetHandle navMesh = registry.get<NavMeshSurfaceComponent>(entity).NavMeshData;
			const uint64_t handle = static_cast<uint64_t>(navMesh);
			const uint64_t id = static_cast<uint64_t>(registry.get<IDComponent>(entity).ID);
			// A re-import (another bake, a file change) keeps the handle and bumps the version.
			const uint64_t version = handle != 0 ? assets.GetAssetVersion(navMesh) : 0;
			// Order-independent: a sum of mixed values.
			signature += (handle * 0xBF58476D1CE4E5B9ull) ^ (id * 0x94D049BB133111EBull) ^ (version * 0xD6E8FEB86659FD93ull) ^
				(registry.all_of<WorldTransformComponent>(entity) && registry.get<WorldTransformComponent>(entity).ActiveInHierarchy ? 1u : 0u);
		}
		return signature;
	}

	bool NavigationSystem::EnsureNavMesh()
	{
		const uint64_t signature = ComputeSurfaceSignature();
		if (signature != m_SurfaceSignature)
		{
			m_SurfaceSignature = signature;
			m_LookedForNavMesh = false;
			if (m_Query)
				DropNavMesh();
		}
		if (m_Query)
			return true;
		if (m_LookedForNavMesh)
			return false;
		m_LookedForNavMesh = true;
		for (const Entity& entity : m_Scene.GetEntitiesInHierarchyOrder())
		{
			const NavMeshSurfaceComponent* surface = entity.TryGetComponent<NavMeshSurfaceComponent>();
			if (!surface || static_cast<uint64_t>(surface->NavMeshData) == 0 || !entity.IsActiveInHierarchy())
				continue;
			if (m_Query)
			{
				MP_CORE_WARN("Navigation: '{}' has another baked NavMeshSurface; agents use the first one only", entity.GetName());
				continue;
			}
			Ref<NavMeshData> data = AssetManager::GetAsset<NavMeshData>(surface->NavMeshData);
			if (!data)
			{
				MP_CORE_WARN("Navigation: the navmesh of '{}' could not be loaded (bake it again)", entity.GetName());
				continue;
			}
			Result<Scope<NavMeshQuery>> query = NavMeshQuery::Create(*data);
			if (query.IsError())
			{
				MP_CORE_WARN("Navigation: the navmesh of '{}' is unusable: {}", entity.GetName(), query.GetError());
				continue;
			}
			dtCrowd* crowd = dtAllocCrowd();
			// The crowd places agents within 2 x maxRadius: keep that box a few navmesh widths at most.
			const glm::vec3 size = data->GetBoundsMax() - data->GetBoundsMin();
			const float maxRadius = std::min(std::max(1.0f, data->GetSettings().AgentRadius * 4.0f), 8.0f * std::min(size.x, size.z));
			if (crowd == nullptr || !crowd->init(MaxAgents, maxRadius, (*query)->GetNavMesh()))
			{
				dtFreeCrowd(crowd);
				MP_CORE_WARN("Navigation: out of memory for the agents of '{}'", entity.GetName());
				continue;
			}
			// Four avoidance qualities, cheapest first (Recast's demo settings).
			dtObstacleAvoidanceParams avoidance = *crowd->getObstacleAvoidanceParams(0);
			constexpr unsigned char Levels[4][3] = { { 5, 2, 1 }, { 5, 2, 2 }, { 7, 2, 3 }, { 7, 3, 3 } };
			for (int level = 0; level < 4; level++)
			{
				avoidance.velBias = 0.5f;
				avoidance.adaptiveDivs = Levels[level][0];
				avoidance.adaptiveRings = Levels[level][1];
				avoidance.adaptiveDepth = Levels[level][2];
				crowd->setObstacleAvoidanceParams(level, &avoidance);
			}
			dtQueryFilter* filter = crowd->getEditableFilter(0);
			filter->setIncludeFlags(0xFFFF);
			filter->setExcludeFlags(0);
			m_Data = std::move(data);
			m_Query = std::move(query).GetValue();
			m_Crowd = crowd;
			m_MaxAgentRadius = maxRadius;
		}
		return m_Query != nullptr;
	}

	const NavMeshQuery* NavigationSystem::GetQuery()
	{
		return EnsureNavMesh() ? m_Query.get() : nullptr;
	}

	const NavMeshData* NavigationSystem::GetNavMeshData()
	{
		return EnsureNavMesh() ? m_Data.get() : nullptr;
	}

	void NavigationSystem::OnUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		const float deltaTime = timestep.GetSeconds();
		if (!(deltaTime > 0.0f))
			return;
		SyncAgents();
		if (!m_Crowd)
			return;
		m_Crowd->update(deltaTime, nullptr);
		WriteBack(timestep);
	}

	void NavigationSystem::SyncAgents()
	{
		entt::registry& registry = m_Scene.GetRegistry();
		for (auto& [id, state] : m_Agents)
			state.Seen = false;
		for (entt::entity handle : registry.view<NavMeshAgentComponent>())
		{
			const Entity entity(handle, &m_Scene);
			if (!entity.IsActiveInHierarchy())
				continue;
			AgentState& state = m_Agents[entity.GetUUID()];
			state.Handle = handle;
			state.Seen = true;
		}
		for (auto it = m_Agents.begin(); it != m_Agents.end();)
		{
			if (it->second.Seen)
			{
				++it;
				continue;
			}
			RemoveAgent(it->second);
			it = m_Agents.erase(it);
		}
		if (m_Agents.empty())
			return;
		if (!EnsureNavMesh())
		{
			if (!m_WarnedNoNavMesh)
				MP_CORE_WARN("Navigation: scene '{}' has NavMeshAgents but no baked NavMeshSurface (bake one with navigation.bake)", m_Scene.GetName());
			m_WarnedNoNavMesh = true;
			return;
		}

		const dtQueryFilter& filter = m_Query->GetFilter();
		for (auto& [id, state] : m_Agents)
		{
			const Entity entity(state.Handle, &m_Scene);
			NavMeshAgentComponent& component = registry.get<NavMeshAgentComponent>(state.Handle);
			if (state.CrowdIndex < 0 && !AddAgent(id, state, component))
				continue;
			ApplyParameters(state, component, false);
			if (component.IsStopped != state.Stopped)
			{
				state.Stopped = component.IsStopped;
				if (state.Stopped)
					m_Crowd->resetMoveTarget(state.CrowdIndex);
				else if (state.HasTarget && !state.Arrived)
					RequestTarget(state);
			}
			// Scripts move the entity (a CharacterController): the agent follows it along the navmesh.
			if (!component.UpdatePosition)
			{
				const glm::vec3 position = GetWorldPosition(m_Scene, entity) - glm::vec3(0.0f, component.BaseOffset, 0.0f);
				if (dtCrowdAgent* agent = m_Crowd->getEditableAgent(state.CrowdIndex); agent && agent->active && NavMeshQuery::IsUsablePoint(position))
				{
					agent->corridor.movePosition(&position.x, m_Query->GetQuery(), &filter);
					dtVcopy(agent->npos, agent->corridor.getPos());
				}
			}
		}
	}

	bool NavigationSystem::AddAgent(UUID id, AgentState& state, const NavMeshAgentComponent& component)
	{
		const Entity entity(state.Handle, &m_Scene);
		const glm::vec3 position = GetWorldPosition(m_Scene, entity) - glm::vec3(0.0f, component.BaseOffset, 0.0f);
		if (!NavMeshQuery::IsUsablePoint(position))
		{
			if (!state.WarnedOffMesh)
				MP_CORE_WARN("Navigation: the NavMeshAgent of '{}' (entity {}) is too far from the origin to be on the navmesh", entity.GetName(), id);
			state.WarnedOffMesh = true;
			return false;
		}
		const dtCrowdAgentParams parameters = MakeAgentParameters(state, component);
		const int index = m_Crowd->addAgent(&position.x, &parameters);
		if (index < 0)
		{
			if (!m_WarnedAgentLimit)
				MP_CORE_WARN("Navigation: '{}' is not simulated: at most {} NavMeshAgents move at once", entity.GetName(), MaxAgents);
			m_WarnedAgentLimit = true;
			return false;
		}
		if (m_Crowd->getAgent(index)->state == DT_CROWDAGENT_STATE_INVALID)
		{
			m_Crowd->removeAgent(index);
			if (!state.WarnedOffMesh)
				MP_CORE_WARN("Navigation: the NavMeshAgent of '{}' (entity {}) is not on the navmesh; it waits until it is (Warp puts it there)", entity.GetName(), id);
			state.WarnedOffMesh = true;
			return false;
		}
		state.CrowdIndex = index;
		state.WarnedOffMesh = false;
		state.Stopped = component.IsStopped;
		ApplyParameters(state, component, true);
		if (state.HasTarget && !state.Arrived && !state.Stopped)
			RequestTarget(state);
		return true;
	}

	void NavigationSystem::RemoveAgent(AgentState& state)
	{
		if (state.CrowdIndex >= 0 && m_Crowd)
			m_Crowd->removeAgent(state.CrowdIndex);
		state.CrowdIndex = -1;
	}

	void NavigationSystem::ApplyParameters(AgentState& state, const NavMeshAgentComponent& component, bool force)
	{
		if (!force && state.SpeedLimit == component.Speed && state.AccelerationLimit == component.Acceleration && state.RadiusApplied == component.Radius && state.HeightApplied == component.Height &&
			state.AvoidanceApplied == component.ObstacleAvoidance && state.QualityApplied == component.AvoidanceQuality)
			return;
		const dtCrowdAgentParams parameters = MakeAgentParameters(state, component);
		m_Crowd->updateAgentParameters(state.CrowdIndex, &parameters);
		state.SpeedLimit = component.Speed;
		state.AccelerationLimit = component.Acceleration;
		state.RadiusApplied = component.Radius;
		state.HeightApplied = component.Height;
		state.AvoidanceApplied = component.ObstacleAvoidance;
		state.QualityApplied = component.AvoidanceQuality;
	}

	dtCrowdAgentParams NavigationSystem::MakeAgentParameters(AgentState& state, const NavMeshAgentComponent& component)
	{
		const dtCrowdAgentParams parameters = MakeParameters(component, m_MaxAgentRadius);
		if (parameters.radius < component.Radius && !state.WarnedRadius)
		{
			const Entity entity(state.Handle, &m_Scene);
			MP_CORE_WARN("Navigation: the NavMeshAgent of '{}' has Radius {} but the navmesh's agents reach {} at most (4 x its AgentRadius, at least 1); it avoids others as {}", entity.GetName(), component.Radius,
				m_MaxAgentRadius, parameters.radius);
		}
		state.WarnedRadius = parameters.radius < component.Radius;
		return parameters;
	}

	void NavigationSystem::RequestTarget(AgentState& state)
	{
		if (state.CrowdIndex < 0 || !m_Query)
			return;
		const glm::vec3 extents = m_Query->GetSearchExtents();
		dtPolyRef reference = 0;
		float nearest[3];
		if (dtStatusFailed(m_Query->GetQuery()->findNearestPoly(&state.Target.x, &extents.x, &m_Query->GetFilter(), &reference, nearest)) || reference == 0)
		{
			state.HasTarget = false;
			return;
		}
		m_Crowd->requestMoveTarget(state.CrowdIndex, reference, nearest);
		state.Arrived = false;
	}

	float NavigationSystem::ComputeRemainingDistance(const AgentState& state) const
	{
		const dtCrowdAgent* agent = m_Crowd->getAgent(state.CrowdIndex);
		glm::vec3 position(agent->npos[0], agent->npos[1], agent->npos[2]);
		float distance = 0.0f;
		for (int i = 0; i < agent->ncorners; i++)
		{
			const glm::vec3 corner(agent->cornerVerts[i * 3], agent->cornerVerts[i * 3 + 1], agent->cornerVerts[i * 3 + 2]);
			distance += glm::distance(position, corner);
			position = corner;
		}
		// Past the corners Detour looked ahead to: the straight line to the destination (an estimate).
		if (agent->ncorners == 0 || (agent->cornerFlags[agent->ncorners - 1] & DT_STRAIGHTPATH_END) == 0)
			distance += glm::distance(position, state.Target);
		return distance;
	}

	void NavigationSystem::WriteBack(Timestep timestep)
	{
		entt::registry& registry = m_Scene.GetRegistry();
		const float deltaTime = timestep.GetSeconds();
		for (auto& [id, state] : m_Agents)
		{
			if (state.CrowdIndex < 0)
				continue;
			const dtCrowdAgent* agent = m_Crowd->getAgent(state.CrowdIndex);
			if (!agent || !agent->active)
				continue;
			const Entity entity(state.Handle, &m_Scene);
			NavMeshAgentComponent& component = registry.get<NavMeshAgentComponent>(state.Handle);
			const glm::vec3 position(agent->npos[0], agent->npos[1], agent->npos[2]);
			component.Velocity = glm::vec3(agent->vel[0], agent->vel[1], agent->vel[2]);
			if (component.UpdatePosition)
				SetWorldPosition(m_Scene, entity, position + glm::vec3(0.0f, component.BaseOffset, 0.0f));
			if (component.UpdateRotation)
				TurnTowards(m_Scene, entity, component.Velocity, component.AngularSpeed, deltaTime);

			if (!state.HasTarget)
			{
				component.HasPath = false;
				component.RemainingDistance = Infinity;
				continue;
			}
			if (agent->targetState == DT_CROWDAGENT_TARGET_FAILED)
			{
				state.HasTarget = false;
				component.HasPath = false;
				component.RemainingDistance = Infinity;
				continue;
			}
			const float remaining = ComputeRemainingDistance(state);
			if (!state.Arrived && remaining <= std::max(component.StoppingDistance, ArrivalDistance))
			{
				state.Arrived = true;
				if (component.StoppingDistance > ArrivalDistance)
					m_Crowd->resetMoveTarget(state.CrowdIndex);
			}
			component.HasPath = !state.Arrived;
			component.RemainingDistance = remaining;
		}
	}

	NavigationSystem::AgentState* NavigationSystem::FindAgent(Entity entity)
	{
		auto it = m_Agents.find(entity.GetUUID());
		return it == m_Agents.end() ? nullptr : &it->second;
	}

	Result<NavigationSystem::AgentState*> NavigationSystem::RequireAgent(Entity entity, std::string_view method)
	{
		if (!entity || entity.GetScene() != &m_Scene || !m_Scene.IsValid(entity))
			return Error("{}: the entity is not valid", method);
		if (!entity.HasComponent<NavMeshAgentComponent>())
			return Error("{}: '{}' has no NavMeshAgent", method, entity.GetName());
		if (!entity.IsActiveInHierarchy())
			return Error("{}: '{}' is inactive", method, entity.GetName());
		AgentState& state = m_Agents[entity.GetUUID()];
		state.Handle = entity.GetHandle();
		return &state;
	}

	Result<bool> NavigationSystem::SetDestination(Entity entity, const glm::vec3& destination)
	{
		Result<AgentState*> agent = RequireAgent(entity, "NavMeshAgent.SetDestination");
		if (agent.IsError())
			return Error(agent.GetError());
		if (!Math::IsFinite(destination))
			return Error("NavMeshAgent.SetDestination: the destination is not finite");
		if (!EnsureNavMesh())
			return false;
		const std::optional<glm::vec3> nearest = m_Query->SamplePosition(destination, glm::length(m_Query->GetSearchExtents()));
		if (!nearest)
			return false;
		AgentState& state = **agent;
		state.Target = *nearest;
		state.HasTarget = true;
		state.Arrived = false;
		NavMeshAgentComponent& component = entity.GetComponent<NavMeshAgentComponent>();
		component.Destination = *nearest;
		component.HasPath = true;
		component.RemainingDistance = glm::distance(GetWorldPosition(m_Scene, entity) - glm::vec3(0.0f, component.BaseOffset, 0.0f), *nearest);
		if (state.CrowdIndex >= 0 && !component.IsStopped)
			RequestTarget(state);
		return true;
	}

	Result<void> NavigationSystem::Stop(Entity entity)
	{
		Result<AgentState*> agent = RequireAgent(entity, "NavMeshAgent.Stop");
		if (agent.IsError())
			return Error(agent.GetError());
		AgentState& state = **agent;
		state.HasTarget = false;
		state.Arrived = false;
		if (state.CrowdIndex >= 0 && m_Crowd)
			m_Crowd->resetMoveTarget(state.CrowdIndex);
		NavMeshAgentComponent& component = entity.GetComponent<NavMeshAgentComponent>();
		component.HasPath = false;
		component.RemainingDistance = Infinity;
		return {};
	}

	Result<bool> NavigationSystem::Warp(Entity entity, const glm::vec3& position)
	{
		Result<AgentState*> agent = RequireAgent(entity, "NavMeshAgent.Warp");
		if (agent.IsError())
			return Error(agent.GetError());
		if (!Math::IsFinite(position))
			return Error("NavMeshAgent.Warp: the position is not finite");
		if (!EnsureNavMesh())
			return false;
		const std::optional<glm::vec3> nearest = m_Query->SamplePosition(position, glm::length(m_Query->GetSearchExtents()));
		if (!nearest)
			return false;
		AgentState& state = **agent;
		RemoveAgent(state);
		NavMeshAgentComponent& component = entity.GetComponent<NavMeshAgentComponent>();
		SetWorldPosition(m_Scene, entity, *nearest + glm::vec3(0.0f, component.BaseOffset, 0.0f));
		AddAgent(entity.GetUUID(), state, component);
		return true;
	}

	std::vector<glm::vec3> NavigationSystem::GetAgentCorners(Entity entity) const
	{
		std::vector<glm::vec3> corners;
		auto it = m_Agents.find(entity.GetUUID());
		if (it == m_Agents.end() || it->second.CrowdIndex < 0 || !m_Crowd)
			return corners;
		const dtCrowdAgent* agent = m_Crowd->getAgent(it->second.CrowdIndex);
		corners.emplace_back(agent->npos[0], agent->npos[1], agent->npos[2]);
		for (int i = 0; i < agent->ncorners; i++)
			corners.emplace_back(agent->cornerVerts[i * 3], agent->cornerVerts[i * 3 + 1], agent->cornerVerts[i * 3 + 2]);
		return corners;
	}

	uint32_t NavigationSystem::GetAgentCount() const
	{
		uint32_t count = 0;
		for (const auto& [id, state] : m_Agents)
		{
			if (state.CrowdIndex >= 0)
				count++;
		}
		return count;
	}

}
