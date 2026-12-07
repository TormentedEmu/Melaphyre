#pragma once

// Private to Melaphyre/Physics: the simulation state of joint components (Docs/Design/Joints.md §4). Main
// thread only, except JoltJointCollisionFilter::CanCollide, which Jolt's workers call during a step while
// the main thread leaves the filter alone.

#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Physics/JointComponents.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <variant>

namespace Melaphyre {

	using JointSnapshot = std::variant<FixedJointComponent, HingeJointComponent, SliderJointComponent, DistanceJointComponent, PointJointComponent, SwingTwistJointComponent>;

	// Keeps the two bodies of joints without EnableCollision from colliding. Bodies of such joints get a
	// collision group with this filter whose group ID is their BodyID; pairs are counted (several joints
	// may connect the same bodies).
	class JoltJointCollisionFilter final : public JPH::GroupFilter
	{
	public:
		bool CanCollide(const JPH::CollisionGroup& group1, const JPH::CollisionGroup& group2) const override;

		void AddPair(uint32_t bodyA, uint32_t bodyB);
		void RemovePair(uint32_t bodyA, uint32_t bodyB);
		size_t GetPairCount() const { return m_Pairs.size(); }
	private:
		static uint64_t MakeKey(uint32_t bodyA, uint32_t bodyB);
	private:
		std::map<uint64_t, uint32_t> m_Pairs;
	};

	// The connected side's frame, kept across rebuilds (a body recreated after a collider edit gets the same
	// joint): point and axes in the connected body's local space, or in world space for the world. The joint's
	// own frame comes from its component (Anchor, axes) at every rebuild.
	struct JointFrames
	{
		glm::vec3 ConnectedPoint = glm::vec3(0.0f);
		glm::vec3 ConnectedAxis = glm::vec3(1.0f, 0.0f, 0.0f);
		glm::vec3 ConnectedNormal = glm::vec3(0.0f, 1.0f, 0.0f);
		float InitialDistance = 0.0f; // distance joints: the anchors' distance when the frames were made
	};

	struct JointRecord
	{
		UUID Entity = 0;
		entt::entity Handle = entt::null;
		JointType Type = JointType::Fixed;
		JointSnapshot Snapshot;     // the component values the constraint was made from
		bool HasSnapshot = false;
		bool HasFrames = false;     // frames are made at the first creation and after frame edits
		JointFrames Frames;
		UUID FramesConnectedEntity = 0; // the entity the connected frame refers to (0: the world)
		bool FramesInWorld = false; // the connected frame is in world space
		JPH::Ref<JPH::TwoBodyConstraint> Constraint;
		// BodyID::GetIndexAndSequenceNumber() of the bodies in use. The joint's own body is Jolt's body 2 and the
		// connected one (or the world) Jolt's body 1 (JoltSceneJoints.cpp, MakeSettings).
		uint32_t OwnBody = 0;
		uint32_t ConnectedBodyID = 0;   // HasConnectedBody false: the world
		bool HasConnectedBody = false;
		bool CollisionEnabled = false;  // EnableCollision as the constraint was made with
		bool CollisionPair = false; // the pair is in the collision filter
		bool Broken = false;        // broke this step; the component is removed after the break events
	};

	// A break found after a step, delivered once the step's contact events went out.
	struct PendingJointBreak
	{
		UUID Entity = 0;
		JointType Type = JointType::Fixed;
		UUID Connected = 0;
		float Force = 0.0f;
		float Torque = 0.0f;
	};

}
