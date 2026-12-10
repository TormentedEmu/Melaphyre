#pragma once

// Private to Melaphyre/Physics: per-entity simulation records (Docs/Design/Physics.md §7.2). Main
// thread only, except that Jolt's worker threads read JoltBody (slots, flags, event mask) through
// Body::GetUserData() during a step, while the main thread does not modify them.

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Physics/ColliderGeometry.h"
#include "Melaphyre/Physics/PhysicsTypes.h"
#include "Melaphyre/Scene/Components.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <optional>
#include <variant>
#include <vector>

namespace Melaphyre {

	struct BodyRecord;

	// One collider that is part of a Jolt body. Its index in JoltBody::Slots is the compound child's
	// user data.
	struct ColliderSlot
	{
		UUID ColliderEntity = 0;
		ColliderType Type = ColliderType::Box;
		bool IsTrigger = false;
		float Friction = 0.6f;
		float Restitution = 0.0f;
		bool Dead = false; // the collider's entity was destroyed; queries skip it until the rebuild
	};

	// One Jolt body. Body::GetUserData() points here; the address is stable for the body's lifetime.
	struct JoltBody
	{
		BodyRecord* Record = nullptr;
		JPH::BodyID ID;
		std::vector<ColliderSlot> Slots;
		const JPH::Shape* RootShape = nullptr;      // the shape Slots describe
		const JPH::Shape* CompoundShape = nullptr;  // RootShape without decorators, when it is a compound
		bool IsSensor = false;
		bool HasMixedTriggers = false;
		bool HasDeadSlots = false;
		ContactEventMask EventMask = ContactEventMask::All;

		bool IsValid() const { return !ID.IsInvalid(); }
	};

	enum class RecordType : uint8_t
	{
		Static = 0,
		Rigidbody,
		Character
	};

	enum class BodyKind : uint8_t
	{
		Static = 0,
		Kinematic,
		Dynamic
	};

	using ColliderSnapshot = std::variant<BoxColliderComponent, SphereColliderComponent, CapsuleColliderComponent, MeshColliderComponent>;

	// A collider component the record was built from (including skipped ones), for change detection.
	struct ColliderSource
	{
		UUID Entity = 0;
		entt::entity Handle = entt::null;
		ColliderSnapshot Snapshot;
		AssetHandle Mesh = 0;               // mesh colliders: the resolved mesh (own or MeshRenderer's)
		glm::mat4 Chain = glm::mat4(1.0f);  // local transforms from below the owner down to the collider
		int32_t SlotIndex = -1;             // in the body's Slots; -1 when the collider was skipped
		bool InTriggerBody = false;         // static entities: the slot is in the trigger body
	};

	struct Pose
	{
		glm::vec3 Position = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

		bool operator==(const Pose&) const = default;
	};

	// The simulation state of an entity that owns bodies: a static entity (solid body and/or trigger
	// body), a rigidbody (one moving body with the colliders of its subtree) or a character.
	struct BodyRecord
	{
		UUID Owner = 0;
		entt::entity OwnerHandle = entt::null;
		RecordType Type = RecordType::Static;
		BodyKind Kind = BodyKind::Static;

		JoltBody Main;    // static: solid colliders; rigidbody: the body; character: the inner body
		JoltBody Trigger; // static entities: their trigger colliders

		std::vector<ColliderSource> Sources;
		RigidbodyComponent CachedRigidbody;
		CharacterControllerComponent CachedCharacter;
		uint32_t CachedLayer = 0;
		glm::mat4 LastWorld = glm::mat4(1.0f); // owner world matrix last read or written (bitwise compare)
		glm::vec3 CachedScale = glm::vec3(1.0f); // owner world scale baked into the shapes
		bool HasNonConvexMesh = false;
		bool AllAxesFrozen = false;

		// Mass: the shape the mass properties come from (the solid part of mixed bodies).
		JPH::RefConst<JPH::Shape> MassShape;

		// Interpolation and scripted moves (rigidbodies).
		Pose Previous;
		Pose Current;
		bool Interpolating = false;
		std::optional<Pose> Shown; // the local pose its transform showed before this frame's fixed steps
		bool KeepPrevious = false; // dynamic body placed by MovePosition: interpolate from the old pose
		bool WriteBack = false;    // kinematic body moved by MovePosition/MoveRotation this step
		bool ForceWrite = false;   // write the simulated pose after the next step (interpolation switched off)
		std::optional<glm::vec3> PendingPosition;
		std::optional<glm::quat> PendingRotation;
		glm::vec3 PendingAngularVelocity = glm::vec3(0.0f); // AddTorque(Acceleration), applied next step

		// Characters.
		JPH::Ref<JPH::CharacterVirtual> Character;
		glm::vec3 CharacterVelocity = glm::vec3(0.0f);
		CollisionFlags LastCollisionFlags = CollisionFlags::None;
		// The ground the last Move ended on (CharacterControllerComponent::RideMovingGround): the next one
		// carries the character by how far that entity moved since. Its transform, not the body's velocity:
		// a platform moved by a transform edit has its whole velocity in one physics step and none in the
		// next, and characters move in the scripts' updates, at any rate between steps.
		UUID Ground = 0;
		Pose GroundPose;
		glm::vec3 GroundPoint = glm::vec3(0.0f); // world space: where the character touched it
		glm::vec3 GroundVelocity = glm::vec3(0.0f);
		// The frame and the physics step GroundPose was read in: a second Move in the same one finds
		// ground that has not moved, which is not ground that stopped.
		uint64_t GroundFrame = 0;
		uint64_t GroundStep = 0;
	};

	// The slot a sub-shape belongs to, or -1 (no slots: an empty rigidbody or a character). Only for
	// complete sub-shape IDs produced against the body's current shape (contacts added or persisted
	// in the last step, query hits); never for OnContactRemoved IDs, which refer to an older shape.
	inline int32_t ResolveSlot(const JoltBody& body, const JPH::SubShapeID& subShapeID)
	{
		if (body.Slots.empty())
			return -1;
		// StaticCompoundShapeSettings::Create collapses a single child into the leaf (or a
		// RotatedTranslatedShape), which keeps no compound user data.
		if (body.Slots.size() == 1 || body.CompoundShape == nullptr)
			return 0;

		const auto* compound = static_cast<const JPH::CompoundShape*>(body.CompoundShape);
		JPH::SubShapeID remainder;
		const JPH::uint index = compound->GetSubShapeIndexFromID(subShapeID, remainder);
		if (index >= compound->GetNumSubShapes())
			return -1;
		const uint32_t slot = compound->GetCompoundUserData(index);
		return slot < body.Slots.size() ? static_cast<int32_t>(slot) : -1;
	}

	inline const JoltBody* JoltBodyFromUserData(JPH::uint64 userData)
	{
		return reinterpret_cast<const JoltBody*>(static_cast<uintptr_t>(userData));
	}

	inline JPH::uint64 ToUserData(const JoltBody* body)
	{
		return static_cast<JPH::uint64>(reinterpret_cast<uintptr_t>(body));
	}

}
