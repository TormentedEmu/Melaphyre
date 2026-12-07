#pragma once

#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Navigation/NavMeshQuery.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

class dtCrowd;
struct dtCrowdAgentParams;

namespace Melaphyre {

	class NavMeshData;
	class Scene;
	struct NavMeshAgentComponent;

	// The navigation of a running scene (Docs/Design/Navigation.md §4): loads the baked navmesh of the
	// scene's first NavMeshSurface, answers queries, and moves NavMeshAgents with Detour's crowd (paths,
	// steering, avoidance) once per frame after the scripts, writing their transforms and runtime state.
	// Agents are updated in UUID order (deterministic).
	class NavigationSystem : public ISceneSystem
	{
	public:
		static constexpr std::string_view Name = "Navigation";
		// After scripts (-100) and plugins (-50), so destinations set this frame move agents this frame.
		static constexpr int32_t Order = 100;
		static constexpr int MaxAgents = 256;

		static void Register();
		static void Unregister();
		static NavigationSystem* Get(Scene& scene);

		explicit NavigationSystem(Scene& scene);
		~NavigationSystem() override;

		void OnRuntimeStart() override;
		void OnRuntimeStop() override;
		void OnUpdate(Timestep timestep) override;

		// The navmesh in use (null: the scene has no baked surface).
		const NavMeshQuery* GetQuery();
		const NavMeshData* GetNavMeshData();

		// Agents (the entity must have an active NavMeshAgent; errors name it).
		// Plans a path to the navmesh point nearest `destination`; false when that point is off the navmesh.
		Result<bool> SetDestination(Entity entity, const glm::vec3& destination);
		// Drops the path and halts (Unity's ResetPath).
		Result<void> Stop(Entity entity);
		// Moves the agent (and its entity) to the navmesh point nearest `position` without walking; false
		// when that point is off the navmesh.
		Result<bool> Warp(Entity entity, const glm::vec3& position);
		// The corners of the agent's current path (from its position), for debug drawing.
		std::vector<glm::vec3> GetAgentCorners(Entity entity) const;
		uint32_t GetAgentCount() const;
	private:
		struct AgentState
		{
			entt::entity Handle = entt::null;
			int CrowdIndex = -1;
			bool HasTarget = false;     // a destination was set (and not reached with Stop or StoppingDistance)
			glm::vec3 Target = glm::vec3(0.0f);
			bool Stopped = false;       // IsStopped as last applied
			bool Arrived = false;
			bool WarnedOffMesh = false;
			bool WarnedRadius = false;  // Radius beyond the crowd's largest was reported
			bool Seen = false;
			float SpeedLimit = -1.0f;   // parameters as last applied
			float AccelerationLimit = -1.0f;
			float RadiusApplied = -1.0f;
			float HeightApplied = -1.0f;
			bool AvoidanceApplied = false;
			int QualityApplied = -1;
		};

		// Loads the navmesh of the first baked surface; looks again when the surfaces or their baked
		// navmeshes change (a bake at run time, a surface added, a navmesh re-imported): agents are then
		// placed on the new one.
		bool EnsureNavMesh();
		uint64_t ComputeSurfaceSignature() const;
		void DropNavMesh();
		void SyncAgents();
		bool AddAgent(UUID id, AgentState& state, const NavMeshAgentComponent& component);
		void RemoveAgent(AgentState& state);
		void ApplyParameters(AgentState& state, const NavMeshAgentComponent& component, bool force);
		// The crowd parameters of an agent; a Radius beyond the crowd's largest is clamped (warned once).
		dtCrowdAgentParams MakeAgentParameters(AgentState& state, const NavMeshAgentComponent& component);
		void RequestTarget(AgentState& state);
		void WriteBack(Timestep timestep);
		AgentState* FindAgent(Entity entity);
		Result<AgentState*> RequireAgent(Entity entity, std::string_view method);
		float ComputeRemainingDistance(const AgentState& state) const;
	private:
		Scene& m_Scene;
		Ref<NavMeshData> m_Data;
		Scope<NavMeshQuery> m_Query;
		dtCrowd* m_Crowd = nullptr;
		float m_MaxAgentRadius = 0.0f; // the crowd's (dtCrowd::init)
		bool m_LookedForNavMesh = false;
		uint64_t m_SurfaceSignature = 0;
		bool m_WarnedNoNavMesh = false;
		bool m_WarnedAgentLimit = false;
		std::map<UUID, AgentState> m_Agents; // ordered: deterministic updates
	};

}
