#include "mppch.h"
#include "JoltScene.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/Jolt/JoltQueryFilters.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		struct CharacterShape
		{
			JPH::RefConst<JPH::Shape> Shape;
			EffectiveCollider Capsule;
		};

		// The upright capsule of a character controller with the entity's world scale baked in.
		CharacterShape CreateCharacterShape(const CharacterControllerComponent& controller, const glm::vec3& scale, std::string& outProblem)
		{
			CharacterShape result;
			result.Capsule = ComputeEffectiveCharacter(controller, scale);
			if (!result.Capsule.Valid)
			{
				outProblem = result.Capsule.Problem != nullptr ? result.Capsule.Problem : "invalid capsule";
				return result;
			}
			JPH::Shape::ShapeResult shape = JPH::CapsuleShapeSettings(result.Capsule.HalfCylinderHeight, result.Capsule.Radius).Create();
			if (shape.HasError())
			{
				outProblem = shape.GetError().c_str();
				return result;
			}
			result.Shape = shape.Get();
			return result;
		}

		float GetMaxSlopeRadians(const CharacterControllerComponent& controller)
		{
			const float degrees = std::isfinite(controller.SlopeLimit) ? std::clamp(controller.SlopeLimit, 0.0f, 90.0f) : 45.0f;
			return glm::radians(degrees);
		}

		// Contacts below the center of the bottom hemisphere can support the character.
		JPH::Plane GetSupportingVolume(const EffectiveCollider& capsule)
		{
			const float bottomSphereY = capsule.Center.y - capsule.HalfCylinderHeight;
			return JPH::Plane(JPH::Vec3::sAxisY(), -bottomSphereY);
		}

	}

	void JoltScene::CreateCharacter(BodyRecord& record)
	{
		MP_PROFILE_FUNCTION();

		std::string problem;
		const CharacterShape shape = CreateCharacterShape(record.CachedCharacter, record.CachedScale, problem);
		if (shape.Shape == nullptr)
		{
			WarnOnce(record.Owner, PhysicsWarning::CharacterInvalid, fmt::format("the Character Controller is ignored: {}", problem));
			return;
		}

		JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
		settings->mShape = shape.Shape;
		settings->mShapeOffset = ToJolt(shape.Capsule.Center);
		settings->mUp = JPH::Vec3::sAxisY();
		settings->mMaxSlopeAngle = GetMaxSlopeRadians(record.CachedCharacter);
		settings->mSupportingVolume = GetSupportingVolume(shape.Capsule);
		// The inner body makes the character visible to bodies, triggers and queries.
		settings->mInnerBodyShape = shape.Shape;
		settings->mInnerBodyLayer = MakeObjectLayer(record.CachedLayer, BodyClass::Moving);

		// Upright: Unity's controller capsule never rotates with the entity.
		record.Character = new JPH::CharacterVirtual(settings, ToJoltR(record.Current.Position), JPH::Quat::sIdentity(), ToUserData(&record.Main), System.get());
		record.Main.ID = record.Character->GetInnerBodyID();
		if (!record.Main.IsValid())
		{
			if (Warned.emplace(record.Owner, PhysicsWarning::BodyLimit).second)
				MP_CORE_ERROR("Physics: '{}' has no body: the scene's limit of {} bodies is reached (PhysicsSceneSpecification::MaxBodies)", GetEntity(record.Owner) ? GetEntity(record.Owner).GetName() : "entity", Specification.MaxBodies);
			return;
		}
		record.Main.Slots.clear();
		record.Main.RootShape = shape.Shape.GetPtr();
		record.Main.CompoundShape = nullptr;
		Bodies[record.Main.ID.GetIndexAndSequenceNumber()] = &record.Main;
	}

	void JoltScene::RebuildCharacterShape(BodyRecord& record)
	{
		MP_PROFILE_FUNCTION();

		const entt::registry& registry = SceneRef.GetRegistry();
		const auto* controller = registry.try_get<CharacterControllerComponent>(record.OwnerHandle);
		if (controller == nullptr)
			return;
		record.CachedCharacter = *controller;
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(GetWorld(record.OwnerHandle), position, rotation, scale);
		record.CachedScale = scale;

		if (record.Character == nullptr)
		{
			// It had no valid capsule before; try again with the new values.
			record.Current.Position = position;
			CreateCharacter(record);
			RefreshEventMask(record);
			return;
		}

		std::string problem;
		const CharacterShape shape = CreateCharacterShape(*controller, scale, problem);
		if (shape.Shape == nullptr)
		{
			WarnOnce(record.Owner, PhysicsWarning::CharacterInvalid, fmt::format("the Character Controller keeps its previous capsule: {}", problem));
			return;
		}

		const JPH::ObjectLayer layer = MakeObjectLayer(record.CachedLayer, BodyClass::Moving);
		const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter = System->GetDefaultBroadPhaseLayerFilter(layer);
		const JPH::DefaultObjectLayerFilter objectLayerFilter = System->GetDefaultLayerFilter(layer);
		const QueryBodyFilter bodyFilter(false);
		const QueryShapeFilter shapeFilter(*this, false);
		SuspendPairsOfBody(record.Main);
		// FLT_MAX: no penetration test, the new shape is always accepted.
		record.Character->SetShape(shape.Shape.GetPtr(), FLT_MAX, broadPhaseFilter, objectLayerFilter, bodyFilter, shapeFilter, *TempAllocator);
		record.Character->SetInnerBodyShape(shape.Shape.GetPtr());
		record.Character->SetShapeOffset(ToJolt(shape.Capsule.Center));
		record.Character->SetMaxSlopeAngle(GetMaxSlopeRadians(*controller));
		record.Character->SetSupportingVolume(GetSupportingVolume(shape.Capsule));
		record.Main.RootShape = shape.Shape.GetPtr();
	}

	void JoltScene::SyncCharacterTeleport(BodyRecord& record)
	{
		const glm::mat4 world = GetWorld(record.OwnerHandle);
		if (BitEqual(world, record.LastWorld))
			return;
		record.LastWorld = world;
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(world, position, rotation, scale);
		if (Math::IsFinite(position))
			record.Character->SetPosition(ToJoltR(position));
	}

	CollisionFlags JoltScene::MoveCharacter(BodyRecord& record, const glm::vec3& displacement, float deltaTime)
	{
		MP_PROFILE_FUNCTION();

		if (record.Character == nullptr)
			return CollisionFlags::None;
		SyncCharacterTeleport(record);

		JPH::CharacterVirtual& character = *record.Character;
		const JPH::RVec3 start = character.GetPosition();
		character.SetLinearVelocity(ToJolt(displacement / deltaTime));

		const float stepHeight = std::isfinite(record.CachedCharacter.StepHeight) ? std::max(record.CachedCharacter.StepHeight * std::abs(record.CachedScale.y), 0.0f) : 0.0f;
		JPH::CharacterVirtual::ExtendedUpdateSettings update;
		update.mWalkStairsStepUp = JPH::Vec3(0.0f, stepHeight, 0.0f);
		update.mStickToFloorStepDown = JPH::Vec3(0.0f, -stepHeight, 0.0f);

		const JPH::ObjectLayer layer = MakeObjectLayer(record.CachedLayer, BodyClass::Moving);
		const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter = System->GetDefaultBroadPhaseLayerFilter(layer);
		const JPH::DefaultObjectLayerFilter objectLayerFilter = System->GetDefaultLayerFilter(layer);
		// Triggers never block a character (their events come from the inner body's contacts).
		const QueryBodyFilter bodyFilter(false);
		const QueryShapeFilter shapeFilter(*this, false);
		character.ExtendedUpdate(deltaTime, System->GetGravity(), update, broadPhaseFilter, objectLayerFilter, bodyFilter, shapeFilter, *TempAllocator);

		const JPH::RVec3 end = character.GetPosition();
		record.CharacterVelocity = FromJolt(JPH::Vec3(end - start) / deltaTime);
		record.Current.Position = FromJolt(end);

		// The entity follows right away (Unity's CharacterController.Move is synchronous).
		// Only the position: the entity keeps its own rotation.
		Pose world;
		world.Position = record.Current.Position;
		Pose local;
		if (WorldToLocal(record, world, local))
		{
			SceneRef.GetRegistry().get<TransformComponent>(record.OwnerHandle).Translation = local.Position;
			record.LastWorld = GetWorld(record.OwnerHandle);
		}

		CollisionFlags flags = CollisionFlags::None;
		const float cosSlope = std::cos(GetMaxSlopeRadians(record.CachedCharacter));
		for (const JPH::CharacterContact& contact : character.GetActiveContacts())
		{
			if (!contact.mHadCollision || contact.mWasDiscarded || contact.mIsSensorB)
				continue;
			const float up = contact.mContactNormal.GetY();
			if (up >= cosSlope - 1e-4f)
				flags = flags | CollisionFlags::Below;
			else if (up <= -0.5f)
				flags = flags | CollisionFlags::Above;
			else
				flags = flags | CollisionFlags::Sides;
		}
		record.LastCollisionFlags = flags;
		return flags;
	}

}
