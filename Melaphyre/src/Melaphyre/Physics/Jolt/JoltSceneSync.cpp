#include "mppch.h"
#include "JoltScene.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <Jolt/Physics/Body/BodyLock.h>

namespace Melaphyre {

	namespace {

		bool IsFinite(const Pose& pose)
		{
			return Math::IsFinite(pose.Position) && Math::IsFinite(pose.Rotation);
		}

		JPH::ObjectLayer GetObjectLayer(const BodyRecord& record, const JoltBody& body, uint32_t layer)
		{
			if (record.Type != RecordType::Static)
				return MakeObjectLayer(layer, BodyClass::Moving);
			return MakeObjectLayer(layer, &body == &record.Trigger ? BodyClass::StaticSensor : BodyClass::Static);
		}

	}

	void JoltScene::SyncRigidbodyFields()
	{
		MP_PROFILE_FUNCTION();

		const entt::registry& registry = SceneRef.GetRegistry();
		JPH::BodyInterface& bodies = GetBodyInterface();
		for (auto& [owner, recordPointer] : Records)
		{
			BodyRecord& record = *recordPointer;
			if (!registry.valid(record.OwnerHandle))
				continue;

			const uint32_t layer = GetLayer(record.OwnerHandle, owner);
			if (layer != record.CachedLayer)
				UpdateLayer(record, layer);

			if (record.Type != RecordType::Rigidbody || !record.Main.IsValid())
				continue;
			const RigidbodyComponent* live = registry.try_get<RigidbodyComponent>(record.OwnerHandle);
			if (live == nullptr)
				continue;
			const RigidbodyComponent previous = record.CachedRigidbody;
			record.CachedRigidbody = *live;
			const JPH::BodyID id = record.Main.ID;

			const BodyKind kind = GetRigidbodyKind(*live);
			const bool allFrozen = AreAllAxesFrozen(*live);
			if (allFrozen && !live->IsKinematic && !record.AllAxesFrozen)
				WarnOnce(owner, PhysicsWarning::AllAxesFrozen, "every position and rotation axis is frozen; the rigidbody is simulated as kinematic");
			record.AllAxesFrozen = allFrozen;
			if (kind != record.Kind)
				SetMotionKind(record, kind);
			else if (live->Mass != previous.Mass || live->FreezePosition != previous.FreezePosition || live->FreezeRotation != previous.FreezeRotation)
				ApplyMassProperties(record);

			if (live->LinearDamping != previous.LinearDamping || live->AngularDamping != previous.AngularDamping)
			{
				JPH::BodyLockWrite lock(System->GetBodyLockInterface(), id);
				if (lock.Succeeded() && !lock.GetBody().IsStatic())
				{
					JPH::MotionProperties* motion = lock.GetBody().GetMotionProperties();
					motion->SetLinearDamping(ClampDamping(live->LinearDamping, owner));
					motion->SetAngularDamping(ClampDamping(live->AngularDamping, owner));
				}
			}
			if (live->UseGravity != previous.UseGravity)
				bodies.SetGravityFactor(id, live->UseGravity ? 1.0f : 0.0f);
			if (live->ContinuousCollision != previous.ContinuousCollision && !record.Main.IsSensor)
				bodies.SetMotionQuality(id, live->ContinuousCollision ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete);
			if (!live->Interpolate && record.Interpolating)
			{
				// Interpolation switched off: the simulated pose is written after this step (parents
				// first, and after a pending transform edit has been applied).
				record.Interpolating = false;
				record.ForceWrite = true;
			}
		}
	}

	void JoltScene::SetMotionKind(BodyRecord& record, BodyKind kind)
	{
		JPH::BodyInterface& bodies = GetBodyInterface();
		const JPH::BodyID id = record.Main.ID;
		// A kinematic body keeps its velocity and would drift; Unity stops it.
		if (kind == BodyKind::Kinematic)
			bodies.SetLinearAndAngularVelocity(id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
		record.Kind = kind;
		bodies.SetMotionType(id, kind == BodyKind::Kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
		{
			JPH::BodyLockWrite lock(System->GetBodyLockInterface(), id);
			if (lock.Succeeded())
			{
				const bool hasTriggers = record.Main.IsSensor || record.Main.HasMixedTriggers;
				lock.GetBody().SetCollideKinematicVsNonDynamic(kind == BodyKind::Kinematic && hasTriggers && !record.HasNonConvexMesh);
			}
		}
		ApplyMassProperties(record);
		bodies.InvalidateContactCache(id);
		record.PendingPosition.reset();
		record.PendingRotation.reset();
	}

	void JoltScene::UpdateLayer(BodyRecord& record, uint32_t layer)
	{
		record.CachedLayer = layer;
		JPH::BodyInterface& bodies = GetBodyInterface();
		for (JoltBody* body : { &record.Main, &record.Trigger })
		{
			if (body->IsValid())
			{
				bodies.SetObjectLayer(body->ID, GetObjectLayer(record, *body, layer));
				// Sleeping bodies are not paired again until they wake.
				if (record.Type != RecordType::Static)
					bodies.ActivateBody(body->ID);
			}
		}
	}

	void JoltScene::SyncTransforms(float fixedTimestep)
	{
		MP_PROFILE_FUNCTION();

		const entt::registry& registry = SceneRef.GetRegistry();
		JPH::BodyInterface& bodies = GetBodyInterface();
		for (auto& [owner, recordPointer] : Records)
		{
			BodyRecord& record = *recordPointer;
			if (!registry.valid(record.OwnerHandle))
				continue;

			// A transform that differs from what physics last read or wrote was edited (bitwise: the
			// interpolated poses physics writes never count as edits).
			const glm::mat4 world = GetWorld(record.OwnerHandle);
			const bool edited = !BitEqual(world, record.LastWorld);
			if (edited)
			{
				record.LastWorld = world;
				Pose pose;
				glm::vec3 scale;
				DecomposeColliderTransform(world, pose.Position, pose.Rotation, scale);
				pose.Rotation = glm::normalize(pose.Rotation);
				if (!IsFinite(pose))
					WarnOnce(owner, PhysicsWarning::NonFinitePose, "the transform is not finite; physics ignores it");
				else
				{
					switch (record.Type)
					{
						case RecordType::Static:
						{
							for (JoltBody* body : { &record.Main, &record.Trigger })
							{
								if (!body->IsValid())
									continue;
								JPH::AABox bounds;
								{
									JPH::BodyLockRead lock(System->GetBodyLockInterface(), body->ID);
									if (lock.Succeeded())
										bounds = lock.GetBody().GetWorldSpaceBounds();
								}
								bodies.SetPositionAndRotation(body->ID, ToJoltR(pose.Position), ToJolt(pose.Rotation), JPH::EActivation::DontActivate);
								// Moving a static body does not wake what rests on it.
								{
									JPH::BodyLockRead lock(System->GetBodyLockInterface(), body->ID);
									if (lock.Succeeded())
										bounds.Encapsulate(lock.GetBody().GetWorldSpaceBounds());
								}
								bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
								bodies.ActivateBodiesInAABox(bounds, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
							}
							break;
						}
						case RecordType::Rigidbody:
						{
							if (!record.Main.IsValid())
								break;
							// The edited transform is authoritative: no interpolated pose may overwrite it.
							record.Interpolating = false;
							if (record.Kind == BodyKind::Kinematic)
								bodies.MoveKinematic(record.Main.ID, ToJoltR(pose.Position), ToJolt(pose.Rotation), fixedTimestep);
							else
							{
								// A teleport keeps the velocity (Unity) and resets interpolation (no smear).
								bodies.SetPositionAndRotation(record.Main.ID, ToJoltR(pose.Position), ToJolt(pose.Rotation), JPH::EActivation::Activate);
								record.Previous = pose;
								record.Current = pose;
								record.Interpolating = false;
							}
							break;
						}
						case RecordType::Character:
						{
							if (record.Character != nullptr)
								record.Character->SetPosition(ToJoltR(pose.Position));
							break;
						}
					}
				}
			}

			if (record.Type != RecordType::Rigidbody || !record.Main.IsValid())
				continue;

			const JPH::BodyID id = record.Main.ID;
			if (record.Kind == BodyKind::Kinematic)
			{
				if (record.PendingPosition || record.PendingRotation)
				{
					JPH::RVec3 position;
					JPH::Quat rotation;
					bodies.GetPositionAndRotation(id, position, rotation);
					const JPH::RVec3 target = record.PendingPosition ? ToJoltR(*record.PendingPosition) : position;
					const JPH::Quat targetRotation = record.PendingRotation ? ToJolt(*record.PendingRotation) : rotation;
					bodies.MoveKinematic(id, target, targetRotation, fixedTimestep);
					record.WriteBack = true;
				}
				else if (!edited)
				{
					// MoveKinematic leaves the velocity on the body: without a new target it must stop.
					JPH::Vec3 linear, angular;
					bodies.GetLinearAndAngularVelocity(id, linear, angular);
					if (linear != JPH::Vec3::sZero() || angular != JPH::Vec3::sZero())
						bodies.SetLinearAndAngularVelocity(id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
				}
			}
			else if (record.PendingPosition || record.PendingRotation)
			{
				JPH::RVec3 position;
				JPH::Quat rotation;
				bodies.GetPositionAndRotation(id, position, rotation);
				Pose target;
				target.Position = record.PendingPosition ? *record.PendingPosition : FromJolt(position);
				target.Rotation = record.PendingRotation ? glm::normalize(*record.PendingRotation) : FromJolt(rotation);
				bodies.SetPositionAndRotation(id, ToJoltR(target.Position), ToJolt(target.Rotation), JPH::EActivation::Activate);
				// Interpolate from the pose before the move to where the body is after this step.
				record.Previous = record.Current;
				record.KeepPrevious = true;
			}
			record.PendingPosition.reset();
			record.PendingRotation.reset();

			if (record.Kind == BodyKind::Dynamic && record.PendingAngularVelocity != glm::vec3(0.0f))
				bodies.AddLinearAndAngularVelocity(id, JPH::Vec3::sZero(), ToJolt(record.PendingAngularVelocity));
			record.PendingAngularVelocity = glm::vec3(0.0f);
		}
	}

	void JoltScene::WriteBack()
	{
		MP_PROFILE_FUNCTION();

		const JPH::BodyInterface& bodies = System->GetBodyInterfaceNoLock();
		WriteOrder.clear();
		for (auto& [owner, recordPointer] : Records)
		{
			BodyRecord& record = *recordPointer;
			if (record.Type != RecordType::Rigidbody || !record.Main.IsValid())
				continue;

			JPH::RVec3 position;
			JPH::Quat rotation;
			bodies.GetPositionAndRotation(record.Main.ID, position, rotation);
			Pose pose;
			pose.Position = FromJolt(position);
			pose.Rotation = FromJolt(rotation);
			if (!IsFinite(pose))
			{
				WarnOnce(owner, PhysicsWarning::NonFinitePose, "the simulation produced a non-finite pose; its transform is left unchanged");
				continue;
			}

			// Kinematic bodies are driven by their transform unless MovePosition/MoveRotation moved them.
			const bool driven = record.Kind == BodyKind::Dynamic || record.WriteBack;
			const bool forced = record.ForceWrite;
			record.WriteBack = false;
			record.ForceWrite = false;
			if (!record.KeepPrevious)
				record.Previous = record.Current;
			record.KeepPrevious = false;
			record.Current = pose;
			if (!driven)
				record.Previous = record.Current;

			const bool moved = driven && record.Previous != record.Current;
			if (moved && record.CachedRigidbody.Interpolate)
				record.Interpolating = true;
			else if (forced || (moved && !record.CachedRigidbody.Interpolate))
				WriteOrder.emplace_back(GetDepth(record.OwnerHandle), &record);
		}

		// Parents before children: a child's local pose depends on its parent's new world pose.
		std::sort(WriteOrder.begin(), WriteOrder.end(), [](const auto& a, const auto& b) {
			if (a.first != b.first)
				return a.first < b.first;
			return a.second->Owner < b.second->Owner;
		});
		for (const auto& [depth, record] : WriteOrder)
			WriteWorldPose(*record, record->Current);
	}

	void JoltScene::WriteWorldPose(BodyRecord& record, const Pose& pose)
	{
		entt::registry& registry = SceneRef.GetRegistry();
		if (!registry.valid(record.OwnerHandle))
			return;

		Pose local;
		if (!WorldToLocal(record, pose, local))
			return;
		TransformComponent& transform = registry.get<TransformComponent>(record.OwnerHandle);
		transform.Translation = local.Position;
		transform.SetRotation(local.Rotation);
		// What the next step will read back from the transform: an unchanged transform is no edit.
		record.LastWorld = GetWorld(record.OwnerHandle);
	}

	bool JoltScene::WorldToLocal(BodyRecord& record, const Pose& world, Pose& outLocal)
	{
		const entt::registry& registry = SceneRef.GetRegistry();
		const UUID parentID = registry.get<RelationshipComponent>(record.OwnerHandle).Parent;
		const Entity parent = parentID.IsValid() ? SceneRef.GetEntityByUUID(parentID) : Entity();
		if (!parent)
		{
			outLocal = world;
			return true;
		}

		const glm::mat4 parentWorld = SceneRef.GetWorldTransform(parent);
		glm::vec3 parentPosition, parentScale;
		glm::quat parentRotation;
		DecomposeColliderTransform(parentWorld, parentPosition, parentRotation, parentScale);
		Pose local;
		local.Position = glm::vec3(glm::inverse(parentWorld) * glm::vec4(world.Position, 1.0f));
		local.Rotation = glm::normalize(glm::inverse(parentRotation) * world.Rotation);
		// A parent scaled to zero cannot be inverted: leave the transform alone rather than write NaN.
		if (!(std::abs(glm::determinant(parentWorld)) > 0.0f) || !IsFinite(local))
		{
			WarnOnce(record.Owner, PhysicsWarning::NonFinitePose, "its parent's transform cannot be inverted (zero scale); physics does not move its transform");
			return false;
		}
		outLocal = local;
		return true;
	}

}
