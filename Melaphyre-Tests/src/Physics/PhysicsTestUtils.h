#pragma once

#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Physics/MeshColliderData.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Physics/PhysicsTypes.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Helpers for the physics tests (Docs/Design/Physics.md §21). Scenes are built in code and stepped
// through Scene::OnUpdateRuntime with exactly one fixed step per frame: deterministic, no wall clock.

namespace Melaphyre::Tests {

	inline constexpr float FixedStep = 1.0f / 60.0f;

	// Log messages written since construction.
	class PhysicsLogCapture
	{
	public:
		PhysicsLogCapture();

		bool Contains(LogLevel minimumLevel, std::string_view text) const;
		size_t Count(LogLevel minimumLevel, std::string_view text) const;
	private:
		uint64_t m_Start = 0;
	};

	// Records every contact event; names are entity names.
	class RecordingHandler final : public IPhysicsContactHandler
	{
	public:
		struct Record
		{
			bool Trigger = false;
			ContactPhase Phase = ContactPhase::Enter;
			std::string A; // collision: EntityA, trigger: TriggerEntity
			std::string B; // collision: EntityB, trigger: OtherEntity
			CollisionEvent Collision;
			TriggerEvent TriggerData;
		};

		void OnCollision(const CollisionEvent& event) override;
		void OnTrigger(const TriggerEvent& event) override;

		// Events between the two named entities (either order), optionally of one phase.
		size_t Count(bool trigger, std::string_view a, std::string_view b) const;
		size_t Count(bool trigger, ContactPhase phase, std::string_view a, std::string_view b) const;
		// "collision enter Floor Box" lines, in delivery order.
		const std::vector<std::string>& GetLog() const { return m_Log; }
		const std::vector<Record>& GetRecords() const { return m_Records; }
		void Clear();
	private:
		std::vector<Record> m_Records;
		std::vector<std::string> m_Log;
	};

	// A running scene with a physics scene. With a specification, the physics scene is created from it
	// (the registered factory is restored afterwards). Fails the test if Jolt asserted meanwhile.
	class PhysicsTestWorld
	{
	public:
		PhysicsTestWorld();
		explicit PhysicsTestWorld(const PhysicsSceneSpecification& specification);
		~PhysicsTestWorld();

		PhysicsTestWorld(const PhysicsTestWorld&) = delete;
		PhysicsTestWorld& operator=(const PhysicsTestWorld&) = delete;

		Scene& GetScene() { return *m_Scene; }
		// Valid after Start().
		PhysicsScene& GetPhysics();
		RecordingHandler& GetEvents() { return m_Events; }

		void Start();
		void Stop();
		// One frame of exactly one fixed step each.
		void Step(uint32_t steps = 1);
		// Steps until the entity's body sleeps; false after `maxSteps`.
		bool StepUntilSleeping(Entity entity, uint32_t maxSteps = 600);

		Entity CreateEntity(const std::string& name, const glm::vec3& position, uint64_t uuid = 0);
		Entity CreateStaticBox(const std::string& name, const glm::vec3& position, const glm::vec3& size, uint64_t uuid = 0);
		Entity CreateDynamicBox(const std::string& name, const glm::vec3& position, const glm::vec3& size, uint64_t uuid = 0);
		Entity CreateDynamicSphere(const std::string& name, const glm::vec3& position, float radius, uint64_t uuid = 0);

		// Simulation pose (not the possibly interpolated transform).
		glm::vec3 GetBodyPosition(Entity entity);
		// World position of the entity's transform.
		glm::vec3 GetTransformPosition(Entity entity) const;
	private:
		Ref<Scene> m_Scene;
		RecordingHandler m_Events;
		bool m_CustomFactory = false;
		uint32_t m_AssertsAtStart = 0;
		uint64_t m_LogStart = 0;
	};

	// Mesh data for mesh collider tests, installed as the physics mesh provider while alive:
	//   1 a 20 × 20 quad at y = 0 (two triangles), 2 a closed unit cube, 3 three points on a line (no
	//   convex hull), 4 a mesh without triangles; other handles report an error.
	class ScopedFakeMeshProvider
	{
	public:
		static constexpr uint64_t FloorMesh = 1;
		static constexpr uint64_t CubeMesh = 2;
		static constexpr uint64_t LineMesh = 3;
		static constexpr uint64_t EmptyMesh = 4;
		static constexpr uint64_t MissingMesh = 99;

		ScopedFakeMeshProvider();
		~ScopedFakeMeshProvider();

		ScopedFakeMeshProvider(const ScopedFakeMeshProvider&) = delete;
		ScopedFakeMeshProvider& operator=(const ScopedFakeMeshProvider&) = delete;

		static Result<MeshColliderData> Provide(AssetHandle mesh);
	};

	// Reinitializes the global PhysicsSystem with a worker count for its lifetime (no scene may run).
	class ScopedPhysicsWorkers
	{
	public:
		explicit ScopedPhysicsWorkers(int32_t workerThreads);
		~ScopedPhysicsWorkers();

		ScopedPhysicsWorkers(const ScopedPhysicsWorkers&) = delete;
		ScopedPhysicsWorkers& operator=(const ScopedPhysicsWorkers&) = delete;
	private:
		int32_t m_Previous = -1;
	};

}
