#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <limits>

// Navigation (Docs/Design/Navigation.md): a NavMeshSurface bakes the walkable area of the scene's static
// geometry into a NavMesh asset (Recast); NavMeshAgents walk on it with steering and avoidance (Detour's
// crowd). Distances are metres, angles degrees, speeds per second.

namespace Melaphyre {

	enum class NavMeshGeometry : uint8_t
	{
		PhysicsColliders = 0, // static colliders (no Rigidbody above them), triggers excluded
		RenderMeshes          // static MeshRenderers
	};

	// What a surface bakes from and how; the baked result is NavMeshData (a .navmesh asset).
	struct NavMeshSurfaceComponent
	{
		AssetHandle NavMeshData = 0; // the baked .navmesh (navigation.bake writes it next to the scene)
		NavMeshGeometry UseGeometry = NavMeshGeometry::PhysicsColliders;
		bool CollectChildrenOnly = false; // only this entity and its children, instead of the whole scene
		int32_t IncludeLayers = -1;       // bit mask of the entity layers to bake (-1 = all)
		// The agent the area is baked for: the walkable area keeps AgentRadius from walls, needs AgentHeight
		// of headroom, climbs steps up to StepHeight and slopes up to MaxSlope.
		float AgentRadius = 0.5f;
		float AgentHeight = 2.0f;
		float MaxSlope = 45.0f;
		float StepHeight = 0.4f;
		// Voxel size: smaller follows walls more closely and bakes slower. 0 = AgentRadius / 3.
		float VoxelSize = 0.0f;
		float MinRegionArea = 2.0f; // square metres; smaller islands are dropped

		bool operator==(const NavMeshSurfaceComponent&) const = default;
	};

	// Moves its entity along paths on the scene's navmesh, steering around other agents. Runtime state
	// (written by the NavigationSystem every frame, never saved): HasPath, RemainingDistance, Velocity,
	// Destination; IsStopped pauses the agent without dropping its path.
	struct NavMeshAgentComponent
	{
		float Speed = 3.5f;         // maximum, metres per second
		float Acceleration = 8.0f;  // metres per second squared
		float AngularSpeed = 120.0f; // degrees per second the entity turns towards its movement
		float StoppingDistance = 0.0f;
		float Radius = 0.5f;  // for avoidance (the navmesh keeps the surface's AgentRadius from walls)
		float Height = 2.0f;
		float BaseOffset = 0.0f; // the entity's height above the navmesh
		bool ObstacleAvoidance = true; // steer around other agents (off: walk through them)
		int32_t AvoidanceQuality = 2;  // 0 (cheapest) to 3 (best)
		bool UpdatePosition = true; // false: the agent plans and steers, scripts move the entity (a CharacterController)
		bool UpdateRotation = true;

		// Runtime state.
		bool IsStopped = false;
		bool HasPath = false;
		float RemainingDistance = std::numeric_limits<float>::infinity();
		glm::vec3 Velocity = glm::vec3(0.0f);
		glm::vec3 Destination = glm::vec3(0.0f);

		bool operator==(const NavMeshAgentComponent&) const = default;
	};

	void RegisterNavigationComponents();

}
