#pragma once

// Private to Melaphyre/Physics: the process-wide Jolt objects owned by PhysicsSystem.

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystem.h>

namespace Melaphyre {

	class JoltShapeCache;

	namespace JoltSystemAccess {

		// PhysicsSystem::IsInitialized() must be true.
		JPH::JobSystem& GetJobSystem();
		JoltShapeCache& GetShapeCache();

		// Live PhysicsScene count (Shutdown asserts that none is left).
		void OnSceneCreated();
		void OnSceneDestroyed();

	}

}
