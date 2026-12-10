#include "mppch.h"
#include "PhysicsScene.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/Jolt/JoltScene.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"

#include <Jolt/Physics/Body/BodyLock.h>

namespace Melaphyre {

	namespace {

		float GetMass(JoltScene& scene, JPH::BodyID id)
		{
			JPH::BodyLockRead lock(scene.System->GetBodyLockInterface(), id);
			if (!lock.Succeeded() || lock.GetBody().IsStatic())
				return 0.0f;
			const float inverseMass = lock.GetBody().GetMotionProperties()->GetInverseMassUnchecked();
			return inverseMass > 0.0f ? 1.0f / inverseMass : 0.0f;
		}

		// The record of an entity's rigidbody body, or null with a (rate-limited) warning.
		BodyRecord* FindRigidbody(JoltScene& scene, Entity entity, std::string_view api)
		{
			scene.AssertMainThread();
			if (!entity.IsValid() || entity.GetScene() != &scene.SceneRef)
			{
				scene.WarnRateLimited(api, "the entity is not valid in this scene");
				return nullptr;
			}
			BodyRecord* record = scene.FindRecord(entity.GetUUID());
			if (record == nullptr || record->Type != RecordType::Rigidbody || !record->Main.IsValid())
			{
				scene.WarnRateLimited(api, fmt::format("'{}' has no simulated rigidbody (no Rigidbody component, inactive, or added since the last physics step)", entity.GetName()));
				return nullptr;
			}
			return record;
		}

		BodyRecord* FindCharacter(JoltScene& scene, Entity entity, std::string_view api)
		{
			scene.AssertMainThread();
			if (!entity.IsValid() || entity.GetScene() != &scene.SceneRef)
			{
				scene.WarnRateLimited(api, "the entity is not valid in this scene");
				return nullptr;
			}
			BodyRecord* record = scene.FindRecord(entity.GetUUID());
			if (record == nullptr || record->Type != RecordType::Character || record->Character == nullptr)
			{
				scene.WarnRateLimited(api, fmt::format("'{}' has no simulated Character Controller (missing, inactive, or added since the last physics step)", entity.GetName()));
				return nullptr;
			}
			return record;
		}

		// Jolt squares vector lengths (clamping, sleeping): far beyond any physical value they overflow
		// to infinity and poison the simulation. Arguments are limited well below that.
		constexpr float MaxVectorLength = 1e12f;

		bool CheckFinite(JoltScene& scene, const glm::vec3& value, std::string_view api)
		{
			if (Math::IsFinite(value) && glm::length(value) <= MaxVectorLength)
				return true;
			scene.WarnRateLimited(api, fmt::format("the argument is not finite or larger than {}", MaxVectorLength));
			return false;
		}

	}

	PhysicsSceneSpecification PhysicsSceneSpecification::FromSettings(const PhysicsSettings& settings)
	{
		PhysicsSceneSpecification specification;
		specification.Gravity = settings.Gravity;
		specification.Matrix = CollisionMatrix::FromSettings(settings);
		specification.FixedTimestep = settings.FixedTimestep;
		return specification;
	}

	PhysicsSceneSpecification PhysicsSceneSpecification::FromActiveProject()
	{
		if (const Ref<Project>& project = Project::GetActive())
			return FromSettings(project->GetSettings().Physics);
		return {};
	}

	PhysicsScene::PhysicsScene(Scene& scene, const PhysicsSceneSpecification& specification)
		: m_Scene(CreateScope<JoltScene>(scene, specification))
	{
	}

	PhysicsScene::~PhysicsScene() = default;

	PhysicsScene* PhysicsScene::Get(const Scene& scene)
	{
		return dynamic_cast<PhysicsScene*>(scene.GetSystem(SystemName));
	}

	void PhysicsScene::OnRuntimeStart()
	{
		m_Scene->Start();
	}

	void PhysicsScene::OnRuntimeStop()
	{
		m_Scene->Stop();
	}

	void PhysicsScene::OnFixedUpdate(Timestep fixedTimestep)
	{
		m_Scene->Step(fixedTimestep.GetSeconds());
	}

	void PhysicsScene::OnBeforeFixedUpdate([[maybe_unused]] Timestep fixedTimestep)
	{
		m_Scene->ShowSimulatedPoses();
	}

	void PhysicsScene::OnAfterFixedUpdates()
	{
		m_Scene->ShowRenderedPoses();
	}

	void PhysicsScene::OnLateUpdate([[maybe_unused]] Timestep timestep)
	{
		m_Scene->Interpolate(m_Scene->SceneRef.GetFixedStepAlpha());
	}

	void PhysicsScene::OnEntityDestroyed(Entity entity)
	{
		m_Scene->OnEntityDestroyed(entity);
	}

	void PhysicsScene::OnEntityActiveChanged(Entity entity)
	{
		m_Scene->QueueActivityChange(entity.GetHandle());
	}

	void PhysicsScene::OnEntityParentChanged(Entity entity)
	{
		m_Scene->QueueSubtree(entity.GetHandle());
	}

	void PhysicsScene::Interpolate(float alpha)
	{
		m_Scene->Interpolate(alpha);
	}

	glm::vec3 PhysicsScene::GetGravity() const
	{
		return FromJolt(m_Scene->System->GetGravity());
	}

	void PhysicsScene::SetGravity(const glm::vec3& gravity)
	{
		m_Scene->AssertMainThread();
		if (!CheckFinite(*m_Scene, gravity, "Physics.gravity"))
			return;
		m_Scene->System->SetGravity(ToJolt(gravity));
		// Sleeping bodies would not notice.
		for (auto& [owner, record] : m_Scene->Records)
		{
			if (record->Type == RecordType::Rigidbody && record->Kind == BodyKind::Dynamic && record->Main.IsValid())
				m_Scene->GetBodyInterface().ActivateBody(record->Main.ID);
		}
	}

	bool PhysicsScene::GetLayerCollision(uint32_t layerA, uint32_t layerB) const
	{
		return m_Scene->PairFilter.GetMatrix().Collides(layerA, layerB);
	}

	void PhysicsScene::SetLayerCollision(uint32_t layerA, uint32_t layerB, bool collide)
	{
		m_Scene->AssertMainThread();
		if (layerA >= PhysicsLayerCount || layerB >= PhysicsLayerCount)
		{
			m_Scene->WarnRateLimited("Physics.SetLayerCollision", fmt::format("layers {} and {} are not both in 0..{}", layerA, layerB, PhysicsLayerCount - 1));
			return;
		}
		// Read by Jolt's workers during a step only; this runs between steps.
		m_Scene->PairFilter.GetMatrix().SetCollides(layerA, layerB, collide);
		// Sleeping bodies are not paired again until they wake.
		for (auto& [owner, record] : m_Scene->Records)
		{
			if (record->Type != RecordType::Static && record->Main.IsValid() && (record->CachedLayer == layerA || record->CachedLayer == layerB))
				m_Scene->GetBodyInterface().ActivateBody(record->Main.ID);
		}
	}

	bool PhysicsScene::GetQueriesHitTriggers() const
	{
		return m_Scene->Specification.QueriesHitTriggers;
	}

	void PhysicsScene::SetQueriesHitTriggers(bool hitTriggers)
	{
		m_Scene->Specification.QueriesHitTriggers = hitTriggers;
	}

	void PhysicsScene::AddContactHandler(IPhysicsContactHandler& handler)
	{
		m_Scene->AssertMainThread();
		std::vector<IPhysicsContactHandler*>& handlers = m_Scene->Handlers;
		if (std::find(handlers.begin(), handlers.end(), &handler) == handlers.end())
			handlers.push_back(&handler);
	}

	void PhysicsScene::RemoveContactHandler(IPhysicsContactHandler& handler)
	{
		m_Scene->AssertMainThread();
		std::erase(m_Scene->Handlers, &handler);
		// Without listeners nothing is tracked; contacts are found again when one registers.
		if (m_Scene->Handlers.empty())
			m_Scene->ClearContactState();
	}

	void PhysicsScene::SetContactEventMask(Entity entity, ContactEventMask mask)
	{
		m_Scene->AssertMainThread();
		if (!entity.IsValid() || entity.GetScene() != &m_Scene->SceneRef)
		{
			m_Scene->WarnRateLimited("PhysicsScene::SetContactEventMask", "the entity is not valid in this scene");
			return;
		}
		const UUID id = entity.GetUUID();
		m_Scene->EventMasks[id] = mask;
		if (BodyRecord* record = m_Scene->FindRecord(id))
			m_Scene->RefreshEventMask(*record);
		if (auto tracked = m_Scene->Tracked.find(entity.GetHandle()); tracked != m_Scene->Tracked.end())
		{
			if (BodyRecord* owner = m_Scene->FindRecord(tracked->second.Owner))
				m_Scene->RefreshEventMask(*owner);
		}
	}

	ContactEventMask PhysicsScene::GetContactEventMask(Entity entity) const
	{
		return entity.IsValid() ? m_Scene->GetEventMask(entity.GetUUID()) : ContactEventMask::None;
	}

	bool PhysicsScene::AddForce(Entity entity, const glm::vec3& force, ForceMode mode)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.AddForce");
		if (record == nullptr || !CheckFinite(*m_Scene, force, "Rigidbody.AddForce"))
			return false;
		// Forces do not move kinematic bodies (Unity ignores them too).
		if (record->Kind != BodyKind::Dynamic)
			return false;

		JPH::BodyInterface& bodies = m_Scene->GetBodyInterface();
		const JPH::BodyID id = record->Main.ID;
		switch (mode)
		{
			case ForceMode::Force:
				bodies.AddForce(id, ToJolt(force));
				break;
			case ForceMode::Acceleration:
			{
				const glm::vec3 scaled = force * GetMass(*m_Scene, id);
				if (!CheckFinite(*m_Scene, scaled, "Rigidbody.AddForce"))
					return false;
				bodies.AddForce(id, ToJolt(scaled));
				break;
			}
			case ForceMode::Impulse:
				bodies.AddImpulse(id, ToJolt(force));
				break;
			case ForceMode::VelocityChange:
				bodies.AddLinearVelocity(id, ToJolt(force));
				break;
		}
		return true;
	}

	bool PhysicsScene::AddForceAtPosition(Entity entity, const glm::vec3& force, const glm::vec3& position, ForceMode mode)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.AddForceAtPosition");
		if (record == nullptr || !CheckFinite(*m_Scene, force, "Rigidbody.AddForceAtPosition") || !CheckFinite(*m_Scene, position, "Rigidbody.AddForceAtPosition"))
			return false;
		if (record->Kind != BodyKind::Dynamic)
			return false;

		JPH::BodyInterface& bodies = m_Scene->GetBodyInterface();
		const JPH::BodyID id = record->Main.ID;
		switch (mode)
		{
			case ForceMode::Force:
				bodies.AddForce(id, ToJolt(force), ToJoltR(position));
				break;
			case ForceMode::Acceleration:
			{
				const glm::vec3 scaled = force * GetMass(*m_Scene, id);
				if (!CheckFinite(*m_Scene, scaled, "Rigidbody.AddForceAtPosition"))
					return false;
				bodies.AddForce(id, ToJolt(scaled), ToJoltR(position));
				break;
			}
			case ForceMode::Impulse:
				bodies.AddImpulse(id, ToJolt(force), ToJoltR(position));
				break;
			case ForceMode::VelocityChange:
			{
				const glm::vec3 scaled = force * GetMass(*m_Scene, id);
				if (!CheckFinite(*m_Scene, scaled, "Rigidbody.AddForceAtPosition"))
					return false;
				bodies.AddImpulse(id, ToJolt(scaled), ToJoltR(position));
				break;
			}
		}
		return true;
	}

	bool PhysicsScene::AddTorque(Entity entity, const glm::vec3& torque, ForceMode mode)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.AddTorque");
		if (record == nullptr || !CheckFinite(*m_Scene, torque, "Rigidbody.AddTorque"))
			return false;
		if (record->Kind != BodyKind::Dynamic)
			return false;

		JPH::BodyInterface& bodies = m_Scene->GetBodyInterface();
		const JPH::BodyID id = record->Main.ID;
		switch (mode)
		{
			case ForceMode::Force:
				bodies.AddTorque(id, ToJolt(torque));
				break;
			case ForceMode::Acceleration:
			{
				// An angular acceleration over the next step, without inverting a possibly singular
				// inertia: applied as a velocity change at the next step.
				const glm::vec3 pending = record->PendingAngularVelocity + torque * m_Scene->LastFixedTimestep;
				if (!CheckFinite(*m_Scene, pending, "Rigidbody.AddTorque"))
					return false;
				record->PendingAngularVelocity = pending;
				break;
			}
			case ForceMode::Impulse:
				bodies.AddAngularImpulse(id, ToJolt(torque));
				break;
			case ForceMode::VelocityChange:
				bodies.AddLinearAndAngularVelocity(id, JPH::Vec3::sZero(), ToJolt(torque));
				break;
		}
		return true;
	}

	glm::vec3 PhysicsScene::GetLinearVelocity(Entity entity) const
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.GetVelocity");
		return record != nullptr ? FromJolt(m_Scene->GetBodyInterface().GetLinearVelocity(record->Main.ID)) : glm::vec3(0.0f);
	}

	bool PhysicsScene::SetLinearVelocity(Entity entity, const glm::vec3& velocity)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.SetVelocity");
		if (record == nullptr || !CheckFinite(*m_Scene, velocity, "Rigidbody.SetVelocity"))
			return false;
		if (record->Kind != BodyKind::Dynamic)
		{
			m_Scene->WarnOnce(record->Owner, PhysicsWarning::KinematicVelocity, "velocities of kinematic rigidbodies cannot be set; move them with their transform or MovePosition");
			return false;
		}
		m_Scene->GetBodyInterface().SetLinearVelocity(record->Main.ID, ToJolt(velocity));
		return true;
	}

	glm::vec3 PhysicsScene::GetAngularVelocity(Entity entity) const
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.GetAngularVelocity");
		return record != nullptr ? FromJolt(m_Scene->GetBodyInterface().GetAngularVelocity(record->Main.ID)) : glm::vec3(0.0f);
	}

	bool PhysicsScene::SetAngularVelocity(Entity entity, const glm::vec3& velocity)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.SetAngularVelocity");
		if (record == nullptr || !CheckFinite(*m_Scene, velocity, "Rigidbody.SetAngularVelocity"))
			return false;
		if (record->Kind != BodyKind::Dynamic)
		{
			m_Scene->WarnOnce(record->Owner, PhysicsWarning::KinematicVelocity, "velocities of kinematic rigidbodies cannot be set; move them with their transform or MoveRotation");
			return false;
		}
		m_Scene->GetBodyInterface().SetAngularVelocity(record->Main.ID, ToJolt(velocity));
		return true;
	}

	bool PhysicsScene::MovePosition(Entity entity, const glm::vec3& position)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.MovePosition");
		if (record == nullptr || !CheckFinite(*m_Scene, position, "Rigidbody.MovePosition"))
			return false;
		record->PendingPosition = position;
		return true;
	}

	bool PhysicsScene::MoveRotation(Entity entity, const glm::quat& rotation)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.MoveRotation");
		if (record == nullptr)
			return false;
		if (!Math::IsFinite(rotation) || glm::length(rotation) < 1e-6f)
		{
			m_Scene->WarnRateLimited("Rigidbody.MoveRotation", "the rotation is not a finite, non-zero quaternion");
			return false;
		}
		record->PendingRotation = glm::normalize(rotation);
		return true;
	}

	bool PhysicsScene::Sleep(Entity entity)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.Sleep");
		if (record == nullptr)
			return false;
		m_Scene->GetBodyInterface().DeactivateBody(record->Main.ID);
		return true;
	}

	bool PhysicsScene::WakeUp(Entity entity)
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.WakeUp");
		if (record == nullptr)
			return false;
		m_Scene->GetBodyInterface().ActivateBody(record->Main.ID);
		return true;
	}

	bool PhysicsScene::IsSleeping(Entity entity) const
	{
		BodyRecord* record = FindRigidbody(*m_Scene, entity, "Rigidbody.IsSleeping");
		return record != nullptr && !m_Scene->GetBodyInterface().IsActive(record->Main.ID);
	}

	CollisionFlags PhysicsScene::MoveCharacter(Entity entity, const glm::vec3& displacement)
	{
		// Called from OnFixedUpdate the move covers one fixed step; elsewhere the frame.
		const Scene& scene = m_Scene->SceneRef;
		const float deltaTime = scene.IsInFixedUpdate() ? scene.GetFixedTimestep() : scene.GetLastDeltaTime();
		return MoveCharacter(entity, displacement, deltaTime > 0.0f ? deltaTime : m_Scene->Specification.FixedTimestep);
	}

	CollisionFlags PhysicsScene::MoveCharacter(Entity entity, const glm::vec3& displacement, float deltaTime)
	{
		BodyRecord* record = FindCharacter(*m_Scene, entity, "CharacterController.Move");
		if (record == nullptr || !CheckFinite(*m_Scene, displacement, "CharacterController.Move"))
			return CollisionFlags::None;
		if (!std::isfinite(deltaTime) || deltaTime <= 0.0f)
		{
			m_Scene->WarnRateLimited("CharacterController.Move", fmt::format("the time step {} is not positive; the fixed time step is used", deltaTime));
			deltaTime = m_Scene->Specification.FixedTimestep;
		}
		// The move becomes a velocity (displacement / time step).
		if (!CheckFinite(*m_Scene, displacement / deltaTime, "CharacterController.Move"))
			return CollisionFlags::None;
		return m_Scene->MoveCharacter(*record, displacement, deltaTime);
	}

	bool PhysicsScene::IsCharacterGrounded(Entity entity) const
	{
		BodyRecord* record = FindCharacter(*m_Scene, entity, "CharacterController.IsGrounded");
		return record != nullptr && record->Character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
	}

	glm::vec3 PhysicsScene::GetCharacterVelocity(Entity entity) const
	{
		BodyRecord* record = FindCharacter(*m_Scene, entity, "CharacterController.GetVelocity");
		return record != nullptr ? record->CharacterVelocity : glm::vec3(0.0f);
	}

	glm::vec3 PhysicsScene::GetCharacterGroundVelocity(Entity entity) const
	{
		BodyRecord* record = FindCharacter(*m_Scene, entity, "CharacterController.GetGroundVelocity");
		return record != nullptr ? record->GroundVelocity : glm::vec3(0.0f);
	}

	std::optional<PhysicsBodyInfo> PhysicsScene::GetBodyInfo(Entity entity) const
	{
		m_Scene->AssertMainThread();
		if (!entity.IsValid() || entity.GetScene() != &m_Scene->SceneRef)
			return std::nullopt;
		const BodyRecord* record = m_Scene->FindRecord(entity.GetUUID());
		if (record == nullptr || (!record->Main.IsValid() && !record->Trigger.IsValid()))
			return std::nullopt;

		PhysicsBodyInfo info;
		switch (record->Type)
		{
			case RecordType::Static: info.Type = PhysicsBodyType::Static; break;
			case RecordType::Rigidbody: info.Type = record->Kind == BodyKind::Kinematic ? PhysicsBodyType::Kinematic : PhysicsBodyType::Dynamic; break;
			case RecordType::Character: info.Type = PhysicsBodyType::Character; break;
		}
		info.HasSolidBody = record->Main.IsValid();
		info.HasTriggerBody = record->Trigger.IsValid();
		info.IsSensor = record->Main.IsSensor;
		info.ColliderCount = static_cast<uint32_t>(record->Main.Slots.size() + record->Trigger.Slots.size());
		info.Layer = record->CachedLayer;

		const JPH::BodyID id = record->Main.IsValid() ? record->Main.ID : record->Trigger.ID;
		JPH::BodyLockRead lock(m_Scene->System->GetBodyLockInterface(), id);
		if (lock.Succeeded())
		{
			const JPH::Body& body = lock.GetBody();
			info.IsActive = body.IsActive();
			info.Position = FromJolt(body.GetPosition());
			info.Rotation = FromJolt(body.GetRotation());
			info.CenterOfMass = FromJolt(body.GetCenterOfMassPosition());
			if (!body.IsStatic() && body.GetMotionProperties()->GetInverseMassUnchecked() > 0.0f)
				info.Mass = 1.0f / body.GetMotionProperties()->GetInverseMassUnchecked();
		}
		return info;
	}

	uint32_t PhysicsScene::GetBodyCount() const
	{
		return m_Scene->System->GetNumBodies();
	}

	uint32_t PhysicsScene::GetLastStructureCheckCount() const
	{
		return m_Scene->LastStructureChecks;
	}

	Scene& PhysicsScene::GetScene() const
	{
		return m_Scene->SceneRef;
	}

}
