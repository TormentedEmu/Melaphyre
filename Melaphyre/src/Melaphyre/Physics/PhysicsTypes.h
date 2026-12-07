#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Scene/Entity.h"

#include <glm/glm.hpp>

#include <cstdint>

// Plain types of the physics API (Docs/Architecture.md §4.9, Docs/Design/Physics.md §10-§13). No Jolt
// types appear here: modules above Physics (scripting, the editor) include this header only.

namespace Melaphyre {

	// Layer masks select user layers (EntityInfoComponent::Layer, 0..31): bit i = layer i.
	inline constexpr uint32_t AllPhysicsLayers = 0xFFFFFFFFu;

	// How Rigidbody.AddForce/AddTorque interpret their argument (Unity's ForceMode).
	enum class ForceMode : uint8_t
	{
		Force = 0,      // continuous force (N), scaled by the step time and the mass
		Acceleration,   // continuous acceleration (m/s²), ignores the mass
		Impulse,        // instant impulse (N·s), scaled by the mass
		VelocityChange  // instant velocity change (m/s), ignores the mass
	};

	// Whether a query reports trigger colliders (Unity's QueryTriggerInteraction).
	enum class QueryTriggerInteraction : uint8_t
	{
		UseGlobal = 0, // the scene's QueriesHitTriggers setting
		Ignore,
		Collide
	};

	// Where a character controller touched something during its last Move (Unity's values).
	enum class CollisionFlags : uint8_t
	{
		None = 0,
		Sides = BIT(0),
		Above = BIT(1),
		Below = BIT(2)
	};

	constexpr CollisionFlags operator|(CollisionFlags a, CollisionFlags b)
	{
		return static_cast<CollisionFlags>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
	}

	constexpr bool HasFlag(CollisionFlags flags, CollisionFlags flag)
	{
		return (static_cast<uint8_t>(flags) & static_cast<uint8_t>(flag)) != 0;
	}

	enum class ContactPhase : uint8_t
	{
		Enter = 0,
		Stay,
		Exit
	};

	// Which contact callbacks an entity wants. Contacts are only recorded when one side wants them,
	// so entities without listeners cost nothing beyond the simulation itself.
	enum class ContactEventMask : uint8_t
	{
		None = 0,
		CollisionEnter = BIT(0),
		CollisionStay = BIT(1),
		CollisionExit = BIT(2),
		TriggerEnter = BIT(3),
		TriggerStay = BIT(4),
		TriggerExit = BIT(5),
		Collision = CollisionEnter | CollisionStay | CollisionExit,
		Trigger = TriggerEnter | TriggerStay | TriggerExit,
		All = Collision | Trigger
	};

	constexpr ContactEventMask operator|(ContactEventMask a, ContactEventMask b)
	{
		return static_cast<ContactEventMask>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
	}

	constexpr ContactEventMask operator&(ContactEventMask a, ContactEventMask b)
	{
		return static_cast<ContactEventMask>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
	}

	constexpr bool HasAny(ContactEventMask mask, ContactEventMask bits)
	{
		return (static_cast<uint8_t>(mask) & static_cast<uint8_t>(bits)) != 0;
	}

	struct RaycastHit
	{
		Entity HitEntity;  // the entity whose collider was hit
		Entity BodyEntity; // the entity that owns the body (its rigidbody), or HitEntity
		glm::vec3 Point = glm::vec3(0.0f);
		glm::vec3 Normal = glm::vec3(0.0f);
		float Distance = 0.0f;
	};

	// A contact between two solid colliders. A is the entity with the smaller UUID.
	struct CollisionEvent
	{
		ContactPhase Phase = ContactPhase::Enter;
		Entity EntityA;     // collider owners
		Entity EntityB;
		Entity BodyEntityA; // rigidbody owners (the collider owner for static colliders)
		Entity BodyEntityB;
		glm::vec3 Point = glm::vec3(0.0f);            // world space; the last known contact for Exit
		glm::vec3 Normal = glm::vec3(0.0f);           // from A towards B; negate it for B's view
		glm::vec3 RelativeVelocity = glm::vec3(0.0f); // velocity of B relative to A
		glm::vec3 Impulse = glm::vec3(0.0f);          // estimated impulse on B along Normal (Enter only)
	};

	// A contact in which at least one collider is a trigger. TriggerEntity is the trigger side; when
	// both colliders are triggers, TriggerEntity is the one with the smaller UUID.
	struct TriggerEvent
	{
		ContactPhase Phase = ContactPhase::Enter;
		Entity TriggerEntity;
		Entity TriggerBodyEntity;
		Entity OtherEntity;
		Entity OtherBodyEntity;
	};

	// A joint whose constraint force or torque went past its BreakForce or BreakTorque in a fixed step
	// (Docs/Design/Joints.md §5). The joint no longer acts; its component is removed right after the event,
	// like Unity's OnJointBreak.
	struct JointBreakEvent
	{
		Entity JointEntity;
		JointType Type = JointType::Fixed;
		Entity ConnectedEntity; // invalid when the joint held on to the world
		float Force = 0.0f;     // newtons, in the step that broke it
		float Torque = 0.0f;    // newton metres
	};

	// Receives contact events on the main thread after each fixed step, sorted by entity pair,
	// kind and phase (deterministic), then joint breaks in (entity, joint type) order. Handlers may call
	// any physics or scene API; structural changes take effect at the next step. Exit events caused by
	// destroying an entity are delivered from the destruction itself, while the destroyed entity is still
	// valid (pending destroy).
	class IPhysicsContactHandler
	{
	public:
		virtual ~IPhysicsContactHandler() = default;

		virtual void OnCollision(const CollisionEvent& event) = 0;
		virtual void OnTrigger(const TriggerEvent& event) = 0;
		virtual void OnJointBreak([[maybe_unused]] const JointBreakEvent& event) {}
		// Contacts are recorded only while some handler wants them (handlers of joint breaks alone do not).
		virtual bool WantsContacts() const { return true; }
	};

}
