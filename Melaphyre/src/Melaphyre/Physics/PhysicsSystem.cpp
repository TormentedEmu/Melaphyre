#include "mppch.h"
#include "PhysicsSystem.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Physics/Jolt/JoltShapeCache.h"
#include "Melaphyre/Physics/Jolt/JoltSystemAccess.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>
#include <cstdio>
#include <thread>

namespace Melaphyre {

	namespace {

		struct PhysicsSystemData
		{
			PhysicsSystemSpecification Specification;
			uint32_t WorkerThreads = 0;
			Scope<JPH::Factory> Factory;
			Scope<JPH::JobSystemThreadPool> JobSystem;
			JoltShapeCache ShapeCache;
			uint32_t LiveScenes = 0;
		};

		Scope<PhysicsSystemData> s_Data;
		// Kept across Init/Shutdown: the asset system connects once.
		MeshColliderProvider s_MeshColliderProvider;
		std::atomic<uint32_t> s_AssertFailureCount = 0;

		// Called from Jolt's worker threads: no shared buffers.
		void JoltTrace(const char* format, ...)
		{
			char buffer[1024];
			va_list arguments;
			va_start(arguments, format);
			std::vsnprintf(buffer, sizeof(buffer), format, arguments);
			va_end(arguments);
			MP_CORE_WARN("[Jolt] {}", buffer);
		}

#ifdef JPH_ENABLE_ASSERTS
		bool JoltAssertFailed(const char* expression, const char* message, const char* file, JPH::uint line)
		{
			MP_CORE_ERROR("[Jolt] Assertion '{}' failed: {} ({}:{})", expression, message != nullptr ? message : "", file, line);
			s_AssertFailureCount.fetch_add(1, std::memory_order_relaxed);
			// True breaks into the debugger; without one (tests, players) the failure is only logged.
			return Platform::IsDebuggerAttached();
		}
#endif

		uint32_t ResolveWorkerThreadCount(int32_t requested)
		{
			if (requested >= 0)
				return static_cast<uint32_t>(requested);
			// Leave the main thread and the audio and loading threads a core; small game scenes gain
			// little from more than eight workers.
			const int32_t hardwareThreads = static_cast<int32_t>(std::thread::hardware_concurrency());
			return static_cast<uint32_t>(std::clamp(hardwareThreads - 2, 1, 8));
		}

		Scope<ISceneSystem> CreatePhysicsScene(Scene& scene)
		{
			if (!PhysicsSystem::IsInitialized())
				return nullptr;
			if (const Ref<Project>& project = Project::GetActive())
				scene.SetFixedTimestep(project->GetSettings().Physics.FixedTimestep);
			return CreateScope<PhysicsScene>(scene, PhysicsSceneSpecification::FromActiveProject());
		}

	}

	bool PhysicsSystem::Init(const PhysicsSystemSpecification& specification)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(!s_Data, "PhysicsSystem is initialized twice");

		if (!JPH::VerifyJoltVersionID())
		{
			MP_CORE_ERROR("Physics is unavailable: Jolt was compiled with different settings than the engine (JPH_VERSION_ID mismatch)");
			return false;
		}

		// The allocator hooks come first: every Jolt allocation goes through them.
		JPH::RegisterDefaultAllocator();
		JPH::Trace = JoltTrace;
		JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = JoltAssertFailed;)

		s_Data = CreateScope<PhysicsSystemData>();
		s_Data->Specification = specification;
		s_Data->Factory = CreateScope<JPH::Factory>();
		JPH::Factory::sInstance = s_Data->Factory.get();
		JPH::RegisterTypes();

		s_Data->WorkerThreads = ResolveWorkerThreadCount(specification.WorkerThreads);
		s_Data->JobSystem = CreateScope<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(s_Data->WorkerThreads));
		s_Data->ShapeCache.SetProvider(s_MeshColliderProvider);

		MP_CORE_INFO("Physics initialized (Jolt {}.{}.{}, {} worker threads)", JPH_VERSION_MAJOR, JPH_VERSION_MINOR, JPH_VERSION_PATCH, s_Data->WorkerThreads);
		return true;
	}

	void PhysicsSystem::Shutdown()
	{
		if (!s_Data)
			return;

		MP_CORE_ASSERT(s_Data->LiveScenes == 0, "PhysicsSystem::Shutdown with {} physics scenes still alive", s_Data->LiveScenes);
		// Cooked shapes are released before the type registry goes away.
		s_Data->ShapeCache.Clear();
		// Joins the worker threads.
		s_Data->JobSystem.reset();
		JPH::UnregisterTypes();
		JPH::Factory::sInstance = nullptr;
		s_Data.reset();
	}

	bool PhysicsSystem::IsInitialized()
	{
		return s_Data != nullptr;
	}

	const PhysicsSystemSpecification& PhysicsSystem::GetSpecification()
	{
		static const PhysicsSystemSpecification s_Default;
		return s_Data ? s_Data->Specification : s_Default;
	}

	uint32_t PhysicsSystem::GetWorkerThreadCount()
	{
		return s_Data ? s_Data->WorkerThreads : 0;
	}

	uint32_t PhysicsSystem::GetAssertFailureCount()
	{
		return s_AssertFailureCount.load(std::memory_order_relaxed);
	}

	void PhysicsSystem::SetMeshColliderProvider(MeshColliderProvider provider)
	{
		s_MeshColliderProvider = std::move(provider);
		if (s_Data)
			s_Data->ShapeCache.SetProvider(s_MeshColliderProvider);
	}

	void PhysicsSystem::InvalidateMeshCollider(AssetHandle mesh)
	{
		if (s_Data)
			s_Data->ShapeCache.Invalidate(mesh);
	}

	void PhysicsSystem::RegisterSceneSystem()
	{
		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(PhysicsScene::SystemName);
		descriptor.Order = PhysicsScene::SystemOrder;
		descriptor.RunsInSimulation = true;
		descriptor.Create = CreatePhysicsScene;
		SceneSystemRegistry::Register(std::move(descriptor));
	}

	void PhysicsSystem::UnregisterSceneSystem()
	{
		SceneSystemRegistry::Unregister(PhysicsScene::SystemName);
	}

	namespace JoltSystemAccess {

		JPH::JobSystem& GetJobSystem()
		{
			MP_CORE_ASSERT(s_Data, "PhysicsSystem is not initialized");
			return *s_Data->JobSystem;
		}

		JoltShapeCache& GetShapeCache()
		{
			MP_CORE_ASSERT(s_Data, "PhysicsSystem is not initialized");
			return s_Data->ShapeCache;
		}

		void OnSceneCreated()
		{
			MP_CORE_ASSERT(s_Data, "PhysicsSystem is not initialized");
			s_Data->LiveScenes++;
		}

		void OnSceneDestroyed()
		{
			MP_CORE_ASSERT(s_Data && s_Data->LiveScenes > 0, "Unbalanced physics scene count");
			s_Data->LiveScenes--;
		}

	}

}
