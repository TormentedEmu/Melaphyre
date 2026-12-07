#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Physics/MeshColliderData.h"
#include "Melaphyre/Scene/Entity.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

// Baking (Docs/Design/Navigation.md §2): the static geometry a NavMeshSurface collects, voxelized by Recast
// into one Detour tile. Main thread; deterministic (the same scene bakes the same bytes).

namespace Melaphyre {

	struct NavMeshSurfaceComponent;

	// World-space triangles to bake, counter-clockwise seen from outside.
	struct NavMeshInputGeometry
	{
		std::vector<glm::vec3> Vertices;
		std::vector<uint32_t> Indices;
		uint32_t SourceCount = 0;          // colliders or meshes collected
		std::vector<std::string> Warnings; // skipped sources ("'Rock': mesh 42 has no CPU data")
	};

	// Limits that keep a bake's memory and time bounded.
	inline constexpr uint64_t MaxNavMeshTriangles = 4u * 1024u * 1024u;
	inline constexpr int MaxNavMeshGridSize = 2048;   // voxels along X or Z
	inline constexpr int MaxNavMeshGridHeight = 8191; // voxels along Y (Recast's RC_SPAN_MAX_HEIGHT)

	// The bake settings of a surface (VoxelSize 0 = AgentRadius / 3; voxel height half of that).
	NavMeshBakeSettings MakeNavMeshBakeSettings(const NavMeshSurfaceComponent& surface);

	// The static geometry `surface` (an entity with a NavMeshSurfaceComponent) bakes from: active entities
	// on its layers, without a Rigidbody above them, NavMeshAgent or CharacterController; colliders
	// (triggers excluded) or MeshRenderers. `meshes` supplies mesh triangles (mesh colliders, render meshes).
	NavMeshInputGeometry CollectNavMeshGeometry(Entity surface, const MeshColliderProvider& meshes);

	// Runs Recast and Detour's tile builder. Errors say what to change ("nothing walkable", "too large for
	// the voxel size").
	Result<Ref<NavMeshData>> BakeNavMesh(const NavMeshInputGeometry& geometry, const NavMeshBakeSettings& settings);

}
