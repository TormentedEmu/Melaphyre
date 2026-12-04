#include "PhysicsTestUtils.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Physics/PhysicsSystem.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <doctest/doctest.h>

namespace Melaphyre::Tests {

	namespace {

		std::string NameOf(Entity entity)
		{
			return entity.IsValid() ? entity.GetName() : std::string("<invalid>");
		}

		std::string_view PhaseName(ContactPhase phase)
		{
			switch (phase)
			{
				case ContactPhase::Enter: return "enter";
				case ContactPhase::Stay: return "stay";
				case ContactPhase::Exit: return "exit";
			}
			return "?";
		}

		bool SamePair(const RecordingHandler::Record& record, std::string_view a, std::string_view b)
		{
			return (record.A == a && record.B == b) || (record.A == b && record.B == a);
		}

		PhysicsSceneSpecification s_CustomSpecification;

		Scope<ISceneSystem> CreateCustomPhysicsScene(Scene& scene)
		{
			return CreateScope<PhysicsScene>(scene, s_CustomSpecification);
		}

	}

	PhysicsLogCapture::PhysicsLogCapture()
		: m_Start(Log::GetBuffer()->GetLatestSequence())
	{
	}

	bool PhysicsLogCapture::Contains(LogLevel minimumLevel, std::string_view text) const
	{
		return Count(minimumLevel, text) > 0;
	}

	size_t PhysicsLogCapture::Count(LogLevel minimumLevel, std::string_view text) const
	{
		size_t count = 0;
		for (const LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(m_Start))
		{
			if (entry.Level >= minimumLevel && entry.Message.find(text) != std::string::npos)
				count++;
		}
		return count;
	}

	void RecordingHandler::OnCollision(const CollisionEvent& event)
	{
		Record& record = m_Records.emplace_back();
		record.Trigger = false;
		record.Phase = event.Phase;
		record.A = NameOf(event.EntityA);
		record.B = NameOf(event.EntityB);
		record.Collision = event;
		m_Log.push_back(fmt::format("collision {} {} {}", PhaseName(event.Phase), record.A, record.B));
	}

	void RecordingHandler::OnTrigger(const TriggerEvent& event)
	{
		Record& record = m_Records.emplace_back();
		record.Trigger = true;
		record.Phase = event.Phase;
		record.A = NameOf(event.TriggerEntity);
		record.B = NameOf(event.OtherEntity);
		record.TriggerData = event;
		m_Log.push_back(fmt::format("trigger {} {} {}", PhaseName(event.Phase), record.A, record.B));
	}

	size_t RecordingHandler::Count(bool trigger, std::string_view a, std::string_view b) const
	{
		size_t count = 0;
		for (const Record& record : m_Records)
		{
			if (record.Trigger == trigger && SamePair(record, a, b))
				count++;
		}
		return count;
	}

	size_t RecordingHandler::Count(bool trigger, ContactPhase phase, std::string_view a, std::string_view b) const
	{
		size_t count = 0;
		for (const Record& record : m_Records)
		{
			if (record.Trigger == trigger && record.Phase == phase && SamePair(record, a, b))
				count++;
		}
		return count;
	}

	void RecordingHandler::Clear()
	{
		m_Records.clear();
		m_Log.clear();
	}

	PhysicsTestWorld::PhysicsTestWorld()
		: m_Scene(CreateRef<Scene>("PhysicsTest")), m_AssertsAtStart(PhysicsSystem::GetAssertFailureCount()), m_LogStart(Log::GetBuffer()->GetLatestSequence())
	{
		REQUIRE(PhysicsSystem::IsInitialized());
	}

	PhysicsTestWorld::PhysicsTestWorld(const PhysicsSceneSpecification& specification)
		: PhysicsTestWorld()
	{
		s_CustomSpecification = specification;
		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(PhysicsScene::SystemName);
		descriptor.Order = PhysicsScene::SystemOrder;
		descriptor.RunsInSimulation = true;
		descriptor.Create = CreateCustomPhysicsScene;
		SceneSystemRegistry::Register(std::move(descriptor));
		m_CustomFactory = true;
	}

	PhysicsTestWorld::~PhysicsTestWorld()
	{
		Stop();
		m_Scene.reset();
		if (m_CustomFactory)
			PhysicsSystem::RegisterSceneSystem();
		if (PhysicsSystem::GetAssertFailureCount() != m_AssertsAtStart)
		{
			for (const LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(m_LogStart))
			{
				if (entry.Message.find("[Jolt]") != std::string::npos)
					MESSAGE(entry.Message);
			}
		}
		CHECK(PhysicsSystem::GetAssertFailureCount() == m_AssertsAtStart);
	}

	PhysicsScene& PhysicsTestWorld::GetPhysics()
	{
		PhysicsScene* physics = PhysicsScene::Get(*m_Scene);
		REQUIRE(physics != nullptr);
		return *physics;
	}

	void PhysicsTestWorld::Start()
	{
		m_Scene->OnRuntimeStart();
		GetPhysics().AddContactHandler(m_Events);
	}

	void PhysicsTestWorld::Stop()
	{
		if (!m_Scene || !m_Scene->IsRunning())
			return;
		if (PhysicsScene* physics = PhysicsScene::Get(*m_Scene))
			physics->RemoveContactHandler(m_Events);
		m_Scene->OnRuntimeStop();
	}

	void PhysicsTestWorld::Step(uint32_t steps)
	{
		for (uint32_t i = 0; i < steps; i++)
			m_Scene->OnUpdateRuntime(FixedStep);
	}

	bool PhysicsTestWorld::StepUntilSleeping(Entity entity, uint32_t maxSteps)
	{
		for (uint32_t i = 0; i < maxSteps; i++)
		{
			Step();
			if (GetPhysics().IsSleeping(entity))
				return true;
		}
		return false;
	}

	Entity PhysicsTestWorld::CreateEntity(const std::string& name, const glm::vec3& position, uint64_t uuid)
	{
		Entity entity = uuid != 0 ? m_Scene->CreateEntityWithUUID(UUID(uuid), name) : m_Scene->CreateEntity(name);
		REQUIRE(entity);
		entity.GetTransform().Translation = position;
		return entity;
	}

	Entity PhysicsTestWorld::CreateStaticBox(const std::string& name, const glm::vec3& position, const glm::vec3& size, uint64_t uuid)
	{
		Entity entity = CreateEntity(name, position, uuid);
		entity.AddComponent<BoxColliderComponent>().Size = size;
		return entity;
	}

	Entity PhysicsTestWorld::CreateDynamicBox(const std::string& name, const glm::vec3& position, const glm::vec3& size, uint64_t uuid)
	{
		Entity entity = CreateStaticBox(name, position, size, uuid);
		entity.AddComponent<RigidbodyComponent>();
		return entity;
	}

	Entity PhysicsTestWorld::CreateDynamicSphere(const std::string& name, const glm::vec3& position, float radius, uint64_t uuid)
	{
		Entity entity = CreateEntity(name, position, uuid);
		entity.AddComponent<SphereColliderComponent>().Radius = radius;
		entity.AddComponent<RigidbodyComponent>();
		return entity;
	}

	glm::vec3 PhysicsTestWorld::GetBodyPosition(Entity entity)
	{
		std::optional<PhysicsBodyInfo> info = GetPhysics().GetBodyInfo(entity);
		REQUIRE(info.has_value());
		return info->Position;
	}

	glm::vec3 PhysicsTestWorld::GetTransformPosition(Entity entity) const
	{
		return glm::vec3(m_Scene->GetWorldTransform(entity)[3]);
	}

	ScopedFakeMeshProvider::ScopedFakeMeshProvider()
	{
		PhysicsSystem::SetMeshColliderProvider(&ScopedFakeMeshProvider::Provide);
	}

	ScopedFakeMeshProvider::~ScopedFakeMeshProvider()
	{
		PhysicsSystem::SetMeshColliderProvider({});
	}

	Result<MeshColliderData> ScopedFakeMeshProvider::Provide(AssetHandle mesh)
	{
		MeshColliderData data;
		switch (static_cast<uint64_t>(mesh))
		{
			case FloorMesh:
				data.Name = "Floor";
				data.Positions = { { -10.0f, 0.0f, -10.0f }, { 10.0f, 0.0f, -10.0f }, { 10.0f, 0.0f, 10.0f }, { -10.0f, 0.0f, 10.0f } };
				data.Indices = { 0, 3, 2, 0, 2, 1 }; // counter-clockwise seen from +Y
				return data;
			case CubeMesh:
			{
				data.Name = "Cube";
				// Corner i: x from bit 0, y from bit 1, z from bit 2.
				for (uint32_t i = 0; i < 8; i++)
					data.Positions.emplace_back(i & 1u ? 0.5f : -0.5f, i & 2u ? 0.5f : -0.5f, i & 4u ? 0.5f : -0.5f);
				data.Indices = { 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6 };
				return data;
			}
			case LineMesh:
				data.Name = "Line";
				data.Positions = { { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } };
				data.Indices = { 0, 1, 2 };
				return data;
			case EmptyMesh:
				data.Name = "Empty";
				data.Positions = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } };
				return data;
			default:
				return Error("mesh {} is not loaded", mesh);
		}
	}

	ScopedPhysicsWorkers::ScopedPhysicsWorkers(int32_t workerThreads)
		: m_Previous(PhysicsSystem::GetSpecification().WorkerThreads)
	{
		PhysicsSystem::Shutdown();
		PhysicsSystemSpecification specification;
		specification.WorkerThreads = workerThreads;
		REQUIRE(PhysicsSystem::Init(specification));
	}

	ScopedPhysicsWorkers::~ScopedPhysicsWorkers()
	{
		PhysicsSystem::Shutdown();
		PhysicsSystemSpecification specification;
		specification.WorkerThreads = m_Previous;
		PhysicsSystem::Init(specification);
	}

}
