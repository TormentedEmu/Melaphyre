#pragma once

#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string_view>

// Joints between rigidbodies (Docs/Design/Joints.md): Jolt constraints from components. A joint lives on an
// entity with a Rigidbody and connects that body to ConnectedBody's (an entity with a Rigidbody) or, when
// ConnectedBody is empty, to the world. Positions are in the entity's local space (scaled like its
// colliders); angles in degrees.

namespace Melaphyre {

	enum class JointType : uint8_t
	{
		Fixed = 0,
		Hinge,
		Slider,
		Distance,
		Point,
		SwingTwist
	};

	inline constexpr uint32_t JointTypeCount = 6;

	// "FixedJoint", "HingeJoint", ... (the component names).
	std::string_view JointTypeToComponentName(JointType type);

	// What every joint has.
	struct JointSettings
	{
		UUID ConnectedBody = 0; // an entity with a Rigidbody; 0 = the world
		glm::vec3 Anchor = glm::vec3(0.0f);
		// The connected body's anchor is where Anchor is when the joint is created (true), or ConnectedAnchor
		// in the connected entity's local space (in world space for the world).
		bool AutoConfigureConnectedAnchor = true;
		glm::vec3 ConnectedAnchor = glm::vec3(0.0f);
		float BreakForce = 0.0f;  // newtons; 0 = unbreakable
		float BreakTorque = 0.0f; // newton metres; 0 = unbreakable
		bool EnableCollision = false; // whether the two bodies still collide with each other

		bool operator==(const JointSettings&) const = default;
	};

	// Glues two bodies together.
	struct FixedJointComponent : JointSettings
	{
		bool operator==(const FixedJointComponent&) const = default;
	};

	// A door or wheel: rotation about Axis only.
	struct HingeJointComponent : JointSettings
	{
		glm::vec3 Axis = glm::vec3(1.0f, 0.0f, 0.0f);
		bool UseLimits = false;
		float MinAngle = -90.0f; // -180 to 0
		float MaxAngle = 90.0f;  // 0 to 180
		bool UseMotor = false;
		float MotorTargetVelocity = 0.0f; // degrees per second
		float MotorMaxTorque = 100.0f;    // newton metres
		// Pulls towards SpringTargetAngle when the motor is off (a self-closing door).
		bool UseSpring = false;
		float SpringTargetAngle = 0.0f;
		float SpringFrequency = 2.0f;    // hertz
		float SpringDamping = 0.5f;      // 1 = critically damped
		float FrictionTorque = 0.0f;     // newton metres

		bool operator==(const HingeJointComponent&) const = default;
	};

	// A drawer or piston: movement along Axis only.
	struct SliderJointComponent : JointSettings
	{
		glm::vec3 Axis = glm::vec3(1.0f, 0.0f, 0.0f);
		bool UseLimits = false;
		float MinDistance = -1.0f; // metres from the start position, <= 0
		float MaxDistance = 1.0f;  // >= 0
		bool UseMotor = false;
		float MotorTargetVelocity = 0.0f; // metres per second
		float MotorMaxForce = 1000.0f;    // newtons
		float FrictionForce = 0.0f;       // newtons

		bool operator==(const SliderJointComponent&) const = default;
	};

	// A rope or a rod: keeps the anchors between MinDistance and MaxDistance apart. The connected anchor is
	// not configured automatically by default (anchors made to coincide would be 0 m apart): ConnectedAnchor
	// (0, 0, 0) is the connected entity's origin, or a world position.
	struct DistanceJointComponent : JointSettings
	{
		DistanceJointComponent() { AutoConfigureConnectedAnchor = false; }

		float MinDistance = 0.0f;  // negative = the distance when the joint is created
		float MaxDistance = -1.0f; // negative = the distance when the joint is created
		float SpringFrequency = 0.0f; // hertz; 0 = rigid limits
		float SpringDamping = 0.0f;

		bool operator==(const DistanceJointComponent&) const = default;
	};

	// A ball and socket: the anchors stay together, any rotation.
	struct PointJointComponent : JointSettings
	{
		bool operator==(const PointJointComponent&) const = default;
	};

	// A ragdoll limb: rotation limited to a cone around TwistAxis and a twist range about it.
	struct SwingTwistJointComponent : JointSettings
	{
		glm::vec3 TwistAxis = glm::vec3(1.0f, 0.0f, 0.0f);
		glm::vec3 SwingAxis = glm::vec3(0.0f, 1.0f, 0.0f); // perpendicular to TwistAxis: the plane cone's axis
		float NormalConeAngle = 45.0f; // half angle of the cone around the normal (TwistAxis x SwingAxis), 0 to 180
		float PlaneConeAngle = 45.0f;  // half angle of the cone in the plane, 0 to 180
		float TwistMinAngle = -45.0f;  // -180 to 180
		float TwistMaxAngle = 45.0f;
		float FrictionTorque = 0.0f;

		bool operator==(const SwingTwistJointComponent&) const = default;
	};

}
