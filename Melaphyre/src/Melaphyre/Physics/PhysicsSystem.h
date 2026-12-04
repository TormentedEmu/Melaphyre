#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Physics/MeshColliderData.h"

#include <cstdint>

namespace Melaphyre {

	struct PhysicsSystemSpecification
	{
		// Jolt worker threads: -1 picks clamp(hardware threads - 2, 1, 8); 0 runs every job on the
		// thread that steps the simulation (single-threaded, for debugging). Results are identical
		// for every count.
		int32_t WorkerThreads = -1;
	};

	// Process-wide physics state (Jolt's allocator hooks, type registry, job system and the cooked
	// mesh shapes), shared by every running scene's PhysicsScene (Docs/Design/Physics.md §4).
	// Initialized once by Engine::Initialize; every PhysicsScene must be gone before Shutdown.
	// Main thread only.
	class PhysicsSystem
	{
	public:
		// False (with an error log) when Jolt was built with different settings than the engine;
		// scenes then run without physics.
		static bool Init(const PhysicsSystemSpecification& specification = {});
		static void Shutdown();
		static bool IsInitialized();

		static const PhysicsSystemSpecification& GetSpecification();
		static uint32_t GetWorkerThreadCount();
		// Jolt assertions that failed since Init (Debug and Release builds). Tests require zero.
		static uint32_t GetAssertFailureCount();

		// Connects mesh colliders to the asset system (see MeshColliderData.h). Replacing the provider
		// drops every cooked mesh shape.
		static void SetMeshColliderProvider(MeshColliderProvider provider);
		// Drops the cooked shapes of a mesh (call when the asset is reloaded). Bodies keep the shape
		// they were built with until their collider is rebuilt.
		static void InvalidateMeshCollider(AssetHandle mesh);

		// Registers the PhysicsScene scene system (done by Engine::Initialize after Init).
		static void RegisterSceneSystem();
		static void UnregisterSceneSystem();
	};

}
