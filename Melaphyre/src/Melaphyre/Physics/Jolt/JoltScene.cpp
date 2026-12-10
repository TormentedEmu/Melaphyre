#include "mppch.h"
#include "JoltScene.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/Jolt/JoltSystemAccess.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <Jolt/Physics/Body/BodyLock.h>

namespace Melaphyre {

	namespace {

		constexpr uint32_t MaxBodiesLimit = 0x7FFFFF; // Jolt's cMaxBodiesLimit
		constexpr uint32_t MinTempAllocatorBytes = 64 * 1024;

		bool WantsContacts(const IPhysicsContactHandler* handler)
		{
			return handler->WantsContacts();
		}

		size_t CombineHash(size_t seed, uint64_t value)
		{
			return seed ^ (std::hash<uint64_t>()(value) + 0x9E3779B97F4A7C15ull + (seed << 6) + (seed >> 2));
		}

	}

	size_t SubShapeKeyHash::operator()(const SubShapeKey& key) const
	{
		size_t hash = CombineHash(0, (static_cast<uint64_t>(key.Body1) << 32) | key.SubShape1);
		return CombineHash(hash, (static_cast<uint64_t>(key.Body2) << 32) | key.SubShape2);
	}

	size_t PairKeyHash::operator()(const PairKey& key) const
	{
		size_t hash = CombineHash(0, static_cast<uint64_t>(key.A));
		hash = CombineHash(hash, static_cast<uint64_t>(key.B));
		return CombineHash(hash, key.Trigger ? 1u : 0u);
	}

	bool AreAllAxesFrozen(const RigidbodyComponent& rigidbody)
	{
		return glm::all(rigidbody.FreezePosition) && glm::all(rigidbody.FreezeRotation);
	}

	BodyKind GetRigidbodyKind(const RigidbodyComponent& rigidbody)
	{
		return rigidbody.IsKinematic || AreAllAxesFrozen(rigidbody) ? BodyKind::Kinematic : BodyKind::Dynamic;
	}

	bool BitEqual(const glm::mat4& a, const glm::mat4& b)
	{
		return std::memcmp(&a, &b, sizeof(glm::mat4)) == 0;
	}

	JoltScene::JoltScene(Scene& scene, const PhysicsSceneSpecification& specification)
		: SceneRef(scene), Specification(specification), MainThread(std::this_thread::get_id()), PairFilter(specification.Matrix)
	{
		MP_PROFILE_FUNCTION();

		Specification.MaxBodies = std::clamp(Specification.MaxBodies, 1u, MaxBodiesLimit);
		Specification.MaxBodyPairs = std::max(Specification.MaxBodyPairs, 1u);
		Specification.MaxContactConstraints = std::max(Specification.MaxContactConstraints, 1u);
		Specification.TempAllocatorBytes = std::max(Specification.TempAllocatorBytes, MinTempAllocatorBytes);
		Specification.CollisionSteps = std::max(Specification.CollisionSteps, 1);
		if (!Math::IsFinite(Specification.Gravity))
		{
			MP_CORE_WARN("Physics: the gravity {} is not finite; using (0, -9.81, 0)", Specification.Gravity);
			Specification.Gravity = glm::vec3(0.0f, -9.81f, 0.0f);
		}
		if (!std::isfinite(Specification.FixedTimestep) || Specification.FixedTimestep <= 0.0f)
			Specification.FixedTimestep = 1.0f / 60.0f;
		LastFixedTimestep = Specification.FixedTimestep;

		JoltSystemAccess::OnSceneCreated();
		// The malloc fallback never aborts when the arena runs out (TempAllocatorImpl does).
		TempAllocator = CreateScope<JPH::TempAllocatorImplWithMallocFallback>(Specification.TempAllocatorBytes);
		System = CreateScope<JPH::PhysicsSystem>();
		System->Init(Specification.MaxBodies, 0, Specification.MaxBodyPairs, Specification.MaxContactConstraints, BroadPhaseLayers, ObjectVsBroadPhaseFilter, PairFilter);
		System->SetGravity(ToJolt(Specification.Gravity));
		System->SetContactListener(&Listener);
		System->SetCombineFriction(&CombineFriction);
		System->SetCombineRestitution(&CombineRestitution);
		Listener.SetMinVelocityForRestitution(System->GetPhysicsSettings().mMinVelocityForRestitution);
	}

	JoltScene::~JoltScene()
	{
		Stop();
		System.reset();
		TempAllocator.reset();
		JoltSystemAccess::OnSceneDestroyed();
	}

	void JoltScene::Start()
	{
		MP_PROFILE_FUNCTION();
		AssertMainThread();
		if (Running)
			return;
		Running = true;

		// From now on the scene reports structural changes (notifications and component signals).
		ConnectComponentSignals();
		// Every body in UUID order, added in two batches (Jolt: one body at a time leaves an inefficient
		// broadphase).
		ScanStructure();
		std::vector<JPH::BodyID> staticBatch;
		std::vector<JPH::BodyID> activeBatch;
		for (UUID owner : DirtyOwners)
		{
			const OwnerPlan plan = PlanOwner(owner);
			if (plan.Exists)
				BuildOwner(owner, plan, &staticBatch, &activeBatch);
		}
		DirtyOwners.clear();

		JPH::BodyInterface& bodies = GetBodyInterface();
		if (!staticBatch.empty())
		{
			const JPH::BodyInterface::AddState state = bodies.AddBodiesPrepare(staticBatch.data(), static_cast<int>(staticBatch.size()));
			bodies.AddBodiesFinalize(staticBatch.data(), static_cast<int>(staticBatch.size()), state, JPH::EActivation::DontActivate);
		}
		if (!activeBatch.empty())
		{
			const JPH::BodyInterface::AddState state = bodies.AddBodiesPrepare(activeBatch.data(), static_cast<int>(activeBatch.size()));
			bodies.AddBodiesFinalize(activeBatch.data(), static_cast<int>(activeBatch.size()), state, JPH::EActivation::Activate);
		}
		System->OptimizeBroadPhase();
	}

	void JoltScene::Stop()
	{
		MP_PROFILE_FUNCTION();
		if (!Running)
			return;
		Running = false;

		// No events: the scene is going away. Constraints go before the bodies they point to.
		RemoveAllJoints();
		JPH::BodyInterface& bodies = GetBodyInterface();
		BodyScratch.clear();
		for (auto& [owner, record] : Records)
		{
			if (record->Type == RecordType::Character)
			{
				// The character removes and destroys its inner body itself.
				record->Character = nullptr;
				continue;
			}
			for (JoltBody* body : { &record->Main, &record->Trigger })
			{
				if (body->IsValid())
					BodyScratch.push_back(body->ID);
			}
		}
		if (!BodyScratch.empty())
		{
			bodies.RemoveBodies(BodyScratch.data(), static_cast<int>(BodyScratch.size()));
			bodies.DestroyBodies(BodyScratch.data(), static_cast<int>(BodyScratch.size()));
		}

		DisconnectComponentSignals();
		Records.clear();
		Bodies.clear();
		Tracked.clear();
		DirtyOwners.clear();
		PendingEntities.clear();
		PendingSubtrees.clear();
		Events.clear();
		ClearContactState();
	}

	void JoltScene::Step(float fixedTimestep)
	{
		MP_PROFILE_FUNCTION();
		AssertMainThread();
		if (!Running)
			return;
		if (!std::isfinite(fixedTimestep) || fixedTimestep <= 0.0f)
		{
			WarnRateLimited("PhysicsScene::OnFixedUpdate", fmt::format("ignoring an invalid time step {}", fixedTimestep));
			return;
		}

		LastFixedTimestep = fixedTimestep;
		StepCount++;

		// 1. Structure and fields, in UUID order (deterministic Jolt calls).
		ProcessStructureChanges();
		DetectShapeChanges();
		ApplyStructuralChanges();
		SyncRigidbodyFields();
		SyncTransforms(fixedTimestep);
		SyncJoints();

		// 2. Simulate.
		Listener.SetRecording(std::any_of(Handlers.begin(), Handlers.end(), WantsContacts));
		Listener.BeginStep();
		const JPH::EPhysicsUpdateError error = System->Update(fixedTimestep, Specification.CollisionSteps, TempAllocator.get(), &JoltSystemAccess::GetJobSystem());
		if (error != JPH::EPhysicsUpdateError::None)
		{
			const auto bits = static_cast<uint32_t>(error);
			if (bits & static_cast<uint32_t>(JPH::EPhysicsUpdateError::BodyPairCacheFull))
				WarnRateLimited("Physics.MaxBodyPairs", fmt::format("too many touching body pairs (MaxBodyPairs = {}); contacts were dropped", Specification.MaxBodyPairs));
			if (bits & (static_cast<uint32_t>(JPH::EPhysicsUpdateError::ManifoldCacheFull) | static_cast<uint32_t>(JPH::EPhysicsUpdateError::ContactConstraintsFull)))
				WarnRateLimited("Physics.MaxContactConstraints", fmt::format("too many contacts (MaxContactConstraints = {}); contacts were dropped", Specification.MaxContactConstraints));
		}

		// 3. Results: broken joints, poses, then contact events and joint breaks.
		CheckJointBreaks(fixedTimestep);
		WriteBack();
		ProcessContacts();
		// Handlers may call back into physics: dispatch from a buffer nothing else appends to, then
		// keep its capacity for the next step.
		std::vector<QueuedContactEvent> events;
		events.swap(Events);
		Dispatch(events);
		events.clear();
		if (Events.empty())
			Events.swap(events);
		DispatchJointBreaks();
	}

	void JoltScene::CollectInterpolating()
	{
		// Parents before children: a child's local pose depends on its parent's new world pose.
		WriteOrder.clear();
		for (auto& [owner, record] : Records)
		{
			if (record->Type != RecordType::Rigidbody || !record->Interpolating)
				continue;
			// A transform edited since physics last wrote it (a script, the editor) wins: the next step
			// teleports the body there. Checked before any write, so a parent's new pose is not mistaken for
			// an edit of its child.
			if (!BitEqual(GetWorld(record->OwnerHandle), record->LastWorld))
			{
				record->Interpolating = false;
				continue;
			}
			WriteOrder.emplace_back(GetDepth(record->OwnerHandle), record.get());
		}
		std::sort(WriteOrder.begin(), WriteOrder.end(), [](const auto& a, const auto& b) {
			if (a.first != b.first)
				return a.first < b.first;
			return a.second->Owner < b.second->Owner;
		});
	}

	void JoltScene::ShowSimulatedPoses()
	{
		MP_PROFILE_FUNCTION();
		AssertMainThread();
		if (!Running)
			return;
		CollectInterpolating();
		for (const auto& [depth, record] : WriteOrder)
		{
			if (!record->Shown)
			{
				const TransformComponent& transform = SceneRef.GetRegistry().get<TransformComponent>(record->OwnerHandle);
				record->Shown = Pose{ transform.Translation, transform.Rotation };
			}
			WriteWorldPose(*record, record->Current);
			ShowsSimulatedPoses = true;
		}
	}

	void JoltScene::ShowRenderedPoses()
	{
		MP_PROFILE_FUNCTION();
		AssertMainThread();
		if (!Running || !ShowsSimulatedPoses)
			return;
		ShowsSimulatedPoses = false;
		CollectInterpolating();
		for (const auto& [depth, record] : WriteOrder)
		{
			// A local pose: what is above it shows its own again already. A body that only started moving in
			// these steps shows what it did before them.
			if (record->Shown)
			{
				TransformComponent& transform = SceneRef.GetRegistry().get<TransformComponent>(record->OwnerHandle);
				transform.Translation = record->Shown->Position;
				transform.SetRotation(record->Shown->Rotation);
			}
			record->LastWorld = GetWorld(record->OwnerHandle);
		}
		for (auto& [owner, record] : Records)
			record->Shown.reset();
	}

	void JoltScene::Interpolate(float alpha)
	{
		MP_PROFILE_FUNCTION();
		AssertMainThread();
		if (!Running)
			return;
		alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;

		CollectInterpolating();
		for (const auto& [depth, record] : WriteOrder)
		{
			if (record->Previous == record->Current || alpha >= 1.0f)
			{
				WriteWorldPose(*record, record->Current);
				if (record->Previous == record->Current)
					record->Interpolating = false;
				continue;
			}
			Pose pose;
			pose.Position = glm::mix(record->Previous.Position, record->Current.Position, alpha);
			pose.Rotation = glm::normalize(glm::slerp(record->Previous.Rotation, record->Current.Rotation, alpha));
			WriteWorldPose(*record, pose);
		}
	}

	void JoltScene::OnEntityDestroyed(Entity entity)
	{
		AssertMainThread();
		if (!Running)
			return;

		const UUID id = entity.GetUUID();
		// The survivors hear about it now, while the destroyed entity is still valid (pending destroy).
		std::vector<QueuedContactEvent> exits;
		RemovePairsOfEntity(id, exits);
		if (auto record = Records.find(id); record != Records.end())
		{
			DestroyRecord(*record->second, exits);
			Records.erase(record);
		}
		if (auto tracked = Tracked.find(entity.GetHandle()); tracked != Tracked.end())
		{
			const UUID owner = tracked->second.Owner;
			if (owner != id)
			{
				// A collider of another entity's body: rebuilt at the next step, ignored until then.
				MarkDirty(owner);
				MarkSlotsDead(owner, id);
			}
			Tracked.erase(tracked);
		}
		EventMasks.erase(id);
		DirtyOwners.erase(id);
		Dispatch(exits);
	}

	Entity JoltScene::GetEntity(UUID id) const
	{
		return SceneRef.GetEntityByUUID(id);
	}

	BodyRecord* JoltScene::FindRecord(UUID owner) const
	{
		auto it = Records.find(owner);
		return it != Records.end() ? it->second.get() : nullptr;
	}

	JoltBody* JoltScene::FindBody(JPH::BodyID id) const
	{
		auto it = Bodies.find(id.GetIndexAndSequenceNumber());
		return it != Bodies.end() ? it->second : nullptr;
	}

	glm::mat4 JoltScene::GetWorld(entt::entity entity) const
	{
		return SceneRef.GetWorldTransform(Entity(entity, &SceneRef));
	}

	uint32_t JoltScene::GetDepth(entt::entity entity) const
	{
		const entt::registry& registry = SceneRef.GetRegistry();
		uint32_t depth = 0;
		UUID parent = registry.get<RelationshipComponent>(entity).Parent;
		while (parent.IsValid() && depth <= SceneRef.GetEntityCount())
		{
			const Entity ancestor = SceneRef.GetEntityByUUID(parent);
			if (!ancestor)
				break;
			depth++;
			parent = registry.get<RelationshipComponent>(ancestor.GetHandle()).Parent;
		}
		return depth;
	}

	bool JoltScene::IsBodyActive(uint32_t bodyKey) const
	{
		const JPH::BodyID id(bodyKey);
		return Bodies.contains(bodyKey) && System->GetBodyInterfaceNoLock().IsActive(id);
	}

	uint32_t JoltScene::GetLayer(entt::entity entity, UUID owner)
	{
		const uint32_t layer = SceneRef.GetRegistry().get<EntityInfoComponent>(entity).Layer;
		if (layer < PhysicsLayerCount)
			return layer;
		WarnOnce(owner, PhysicsWarning::LayerClamped, fmt::format("layer {} is out of range (0 to {}); layer {} is used", layer, PhysicsLayerCount - 1, PhysicsLayerCount - 1));
		return PhysicsLayerCount - 1;
	}

	void JoltScene::WarnOnce(UUID entity, PhysicsWarning warning, std::string_view message)
	{
		if (!Warned.emplace(entity, warning).second)
			return;
		const Entity handle = GetEntity(entity);
		MP_CORE_WARN("Physics: '{}': {}", handle ? handle.GetName() : fmt::format("entity {}", entity), message);
	}

	void JoltScene::WarnRateLimited(std::string_view api, std::string_view message) const
	{
		// At most one message per API and second of simulated time (60 steps); never per call.
		auto [entry, inserted] = RateLimitedWarnings.try_emplace(std::string(api), StepCount);
		if (!inserted)
		{
			if (StepCount < entry->second + 60)
				return;
			entry->second = StepCount;
		}
		MP_CORE_WARN("{}: {}", api, message);
	}

	void JoltScene::AssertMainThread() const
	{
		MP_CORE_ASSERT(std::this_thread::get_id() == MainThread, "Physics is used from a thread other than the main thread");
	}

}
