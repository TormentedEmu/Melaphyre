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
			PlaceCharacter(record, position);
	}

	void JoltScene::PlaceCharacter(BodyRecord& record, const glm::vec3& position)
	{
		// Placed elsewhere (a respawn, a parent that carries it): no longer where the ground would take it.
		// A script that turns its character edits the transform too; that leaves it where it is.
		constexpr float SamePlace = 1e-3f;
		if (glm::distance(position, FromJolt(record.Character->GetPosition())) > SamePlace)
			record.Ground = 0;
		record.Character->SetPosition(ToJoltR(position));
	}

	float JoltScene::RideGround(BodyRecord& record, float deltaTime)
	{
		const Entity ground = GetEntity(record.Ground);
		if (!ground)
		{
			record.GroundVelocity = glm::vec3(0.0f);
			return 0.0f;
		}
		Pose pose;
		glm::vec3 scale;
		DecomposeColliderTransform(GetWorld(ground.GetHandle()), pose.Position, pose.Rotation, scale);
		const glm::quat turn = glm::normalize(pose.Rotation * glm::inverse(record.GroundPose.Rotation));
		glm::vec3 offset = pose.Position + turn * (record.GroundPoint - record.GroundPose.Position) - record.GroundPoint;
		const glm::vec3 velocity = offset / deltaTime;
		// NaN and infinite transforms, and jumps Jolt cannot square (it asserts).
		constexpr float MaxSpeed = 1e6f;
		if (!Math::IsFinite(offset) || !Math::IsFinite(turn) || glm::length(velocity) > MaxSpeed)
		{
			record.GroundVelocity = glm::vec3(0.0f);
			return 0.0f;
		}

		if (offset != glm::vec3(0.0f) || record.GroundFrame != SceneRef.GetFrameCount() || record.GroundStep != StepCount)
			record.GroundVelocity = velocity;
		const auto* controller = SceneRef.GetRegistry().try_get<CharacterControllerComponent>(record.OwnerHandle);
		if (controller == nullptr || !controller->RideMovingGround)
			return 0.0f;

		// A rising ground pushes the character up by itself: lifted to where a platform's transform already
		// is, ahead of its body, the character would lose the ground and fall back onto it every frame. A
		// sinking one is followed by the character's own move: Jolt takes a character that sinks more slowly
		// than its ground for one that leaves it.
		const float drop = std::min(offset.y, 0.0f);
		offset.y = 0.0f;
		constexpr float MinDistance = 1e-6f;
		if (glm::length(offset) > MinDistance)
		{
			const JPH::ObjectLayer layer = MakeObjectLayer(record.CachedLayer, BodyClass::Moving);
			const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter = System->GetDefaultBroadPhaseLayerFilter(layer);
			const JPH::DefaultObjectLayerFilter objectLayerFilter = System->GetDefaultLayerFilter(layer);
			const QueryBodyFilter bodyFilter(false);
			const QueryShapeFilter shapeFilter(*this, false);
			record.Character->SetLinearVelocity(ToJolt(offset / deltaTime));
			// No gravity: only the character's own move rests its weight on the bodies below.
			record.Character->Update(deltaTime, JPH::Vec3::sZero(), broadPhaseFilter, objectLayerFilter, bodyFilter, shapeFilter, *TempAllocator);
		}

		// On a turntable the character turns too, about the vertical (its capsule is always upright).
		const float yaw = std::remainder(2.0f * std::atan2(turn.y, turn.w), glm::two_pi<float>());
		constexpr float MinYaw = 1e-5f;
		if (std::abs(yaw) > MinYaw)
		{
			Pose world;
			DecomposeColliderTransform(GetWorld(record.OwnerHandle), world.Position, world.Rotation, scale);
			world.Rotation = glm::normalize(glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * world.Rotation);
			Pose local;
			if (WorldToLocal(record, world, local))
				SceneRef.GetRegistry().get<TransformComponent>(record.OwnerHandle).SetRotation(local.Rotation);
		}
		return drop;
	}

	void JoltScene::UpdateGround(BodyRecord& record)
	{
		const JPH::CharacterVirtual& character = *record.Character;
		const JoltBody* body = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround ? FindBody(character.GetGroundBodyID()) : nullptr;
		// Other characters are not ground to ride: they would carry whoever lands on their head.
		const Entity ground = body != nullptr && body->Record->Type != RecordType::Character ? GetEntity(body->Record->Owner) : Entity();
		if (!ground)
		{
			record.Ground = 0;
			record.GroundVelocity = glm::vec3(0.0f);
			return;
		}
		if (ground.GetUUID() != record.Ground)
			record.GroundVelocity = glm::vec3(0.0f);
		record.Ground = ground.GetUUID();
		glm::vec3 scale;
		DecomposeColliderTransform(GetWorld(ground.GetHandle()), record.GroundPose.Position, record.GroundPose.Rotation, scale);
		record.GroundPoint = FromJolt(character.GetGroundPosition());
		record.GroundFrame = SceneRef.GetFrameCount();
		record.GroundStep = StepCount;
	}

	CollisionFlags JoltScene::MoveCharacter(BodyRecord& record, const glm::vec3& displacement, float deltaTime)
	{
		MP_PROFILE_FUNCTION();

		if (record.Character == nullptr)
			return CollisionFlags::None;
		SyncCharacterTeleport(record);
		// Before and apart from the character's own move, whose velocity and collision flags are then
		// relative to the ground it rides.
		const glm::vec3 drop(0.0f, RideGround(record, deltaTime), 0.0f);

		JPH::CharacterVirtual& character = *record.Character;
		const JPH::RVec3 start = character.GetPosition();
		character.SetLinearVelocity(ToJolt((displacement + drop) / deltaTime));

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
		record.CharacterVelocity = (FromJolt(JPH::Vec3(end - start)) - drop) / deltaTime;
		record.Current.Position = FromJolt(end);

		// The entity follows right away (Unity's CharacterController.Move is synchronous).
		// Only the position: the entity keeps its own rotation (RideGround turns it with a turntable).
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
		UpdateGround(record);
		return flags;
	}

}
