#include "mppch.h"
#include "JoltScene.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <glm/gtc/quaternion.hpp>

#include <cmath>

// Joint components as Jolt constraints (Docs/Design/Joints.md §4). Constraints are made in world space from
// the bodies' simulated poses and frames that survive rebuilds; constraints never outlive their bodies
// (DetachJointsOfBody runs before any body is removed or reshaped).

namespace Melaphyre {

	namespace {

		constexpr float DegreesToRadians = glm::pi<float>() / 180.0f;
		constexpr float MaxJointValue = 1.0e9f;

		struct BodyPose
		{
			glm::vec3 Position = glm::vec3(0.0f);
			glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			glm::vec3 Scale = glm::vec3(1.0f);
		};

		const JointSettings& GetSettings(const JointSnapshot& snapshot)
		{
			return std::visit([](const auto& joint) -> const JointSettings& { return joint; }, snapshot);
		}

		template<typename T>
		bool CopyJoint(const entt::registry& registry, entt::entity entity, JointSnapshot& out)
		{
			if (const T* joint = registry.try_get<T>(entity))
			{
				out = *joint;
				return true;
			}
			return false;
		}

		// A copy of the entity's joint of `type`; false when it has none.
		bool ReadJoint(const entt::registry& registry, entt::entity entity, JointType type, JointSnapshot& out)
		{
			switch (type)
			{
				case JointType::Fixed: return CopyJoint<FixedJointComponent>(registry, entity, out);
				case JointType::Hinge: return CopyJoint<HingeJointComponent>(registry, entity, out);
				case JointType::Slider: return CopyJoint<SliderJointComponent>(registry, entity, out);
				case JointType::Distance: return CopyJoint<DistanceJointComponent>(registry, entity, out);
				case JointType::Point: return CopyJoint<PointJointComponent>(registry, entity, out);
				case JointType::SwingTwist: return CopyJoint<SwingTwistJointComponent>(registry, entity, out);
			}
			return false;
		}

		bool IsFinite(float value)
		{
			return std::isfinite(value) && std::abs(value) <= MaxJointValue;
		}

		bool IsFinite(const glm::vec3& value)
		{
			return IsFinite(value.x) && IsFinite(value.y) && IsFinite(value.z);
		}

		bool IsUsableAxis(const glm::vec3& axis)
		{
			return IsFinite(axis) && glm::dot(axis, axis) > 1.0e-12f;
		}

		// The first field of `fields` that is not finite (named for the warning), or "".
		std::string_view FirstNonFinite(std::initializer_list<std::pair<std::string_view, float>> fields)
		{
			for (const auto& [name, value] : fields)
			{
				if (!IsFinite(value))
					return name;
			}
			return {};
		}

		// Values a constraint cannot be made from; ranges the Inspector enforces are clamped instead.
		Result<void> ValidateJoint(const JointSnapshot& snapshot)
		{
			const JointSettings& settings = GetSettings(snapshot);
			if (!IsFinite(settings.Anchor) || !IsFinite(settings.ConnectedAnchor))
				return Error("the anchors are not finite");
			if (!IsFinite(settings.BreakForce) || !IsFinite(settings.BreakTorque) || settings.BreakForce < 0.0f || settings.BreakTorque < 0.0f)
				return Error("BreakForce and BreakTorque must be finite and not negative");
			if (const auto* hinge = std::get_if<HingeJointComponent>(&snapshot))
			{
				if (!IsUsableAxis(hinge->Axis))
					return Error("Axis must be a finite, non-zero vector");
				if (const std::string_view field = FirstNonFinite({ { "MinAngle", hinge->MinAngle }, { "MaxAngle", hinge->MaxAngle }, { "MotorTargetVelocity", hinge->MotorTargetVelocity },
						{ "MotorMaxTorque", hinge->MotorMaxTorque }, { "SpringTargetAngle", hinge->SpringTargetAngle }, { "SpringFrequency", hinge->SpringFrequency },
						{ "SpringDamping", hinge->SpringDamping }, { "FrictionTorque", hinge->FrictionTorque } });
					!field.empty())
					return Error("{} is not finite", field);
			}
			else if (const auto* slider = std::get_if<SliderJointComponent>(&snapshot))
			{
				if (!IsUsableAxis(slider->Axis))
					return Error("Axis must be a finite, non-zero vector");
				if (const std::string_view field = FirstNonFinite({ { "MinDistance", slider->MinDistance }, { "MaxDistance", slider->MaxDistance }, { "MotorTargetVelocity", slider->MotorTargetVelocity },
						{ "MotorMaxForce", slider->MotorMaxForce }, { "FrictionForce", slider->FrictionForce } });
					!field.empty())
					return Error("{} is not finite", field);
			}
			else if (const auto* distance = std::get_if<DistanceJointComponent>(&snapshot))
			{
				if (const std::string_view field = FirstNonFinite({ { "MinDistance", distance->MinDistance }, { "MaxDistance", distance->MaxDistance }, { "SpringFrequency", distance->SpringFrequency },
						{ "SpringDamping", distance->SpringDamping } });
					!field.empty())
					return Error("{} is not finite", field);
				if (distance->MinDistance >= 0.0f && distance->MaxDistance >= 0.0f && distance->MinDistance > distance->MaxDistance)
					return Error("MinDistance ({}) is greater than MaxDistance ({})", distance->MinDistance, distance->MaxDistance);
			}
			else if (const auto* swingTwist = std::get_if<SwingTwistJointComponent>(&snapshot))
			{
				if (!IsUsableAxis(swingTwist->TwistAxis) || !IsFinite(swingTwist->SwingAxis))
					return Error("TwistAxis must be a finite, non-zero vector and SwingAxis finite");
				if (const std::string_view field = FirstNonFinite({ { "NormalConeAngle", swingTwist->NormalConeAngle }, { "PlaneConeAngle", swingTwist->PlaneConeAngle },
						{ "TwistMinAngle", swingTwist->TwistMinAngle }, { "TwistMaxAngle", swingTwist->TwistMaxAngle }, { "FrictionTorque", swingTwist->FrictionTorque } });
					!field.empty())
					return Error("{} is not finite", field);
				if (swingTwist->TwistMinAngle > swingTwist->TwistMaxAngle)
					return Error("TwistMinAngle ({}) is greater than TwistMaxAngle ({})", swingTwist->TwistMinAngle, swingTwist->TwistMaxAngle);
			}
			return {};
		}

		// The fields the constraint's frames come from: a change re-anchors the joint at the current poses.
		// (EnableCollision rebuilds the constraint with the frames it has.)
		bool FramesDiffer(const JointSnapshot& a, const JointSnapshot& b)
		{
			if (a.index() != b.index())
				return true;
			const JointSettings& left = GetSettings(a);
			const JointSettings& right = GetSettings(b);
			if (left.ConnectedBody != right.ConnectedBody || left.Anchor != right.Anchor || left.AutoConfigureConnectedAnchor != right.AutoConfigureConnectedAnchor ||
				left.ConnectedAnchor != right.ConnectedAnchor)
				return true;
			if (const auto* hinge = std::get_if<HingeJointComponent>(&a))
				return hinge->Axis != std::get<HingeJointComponent>(b).Axis;
			if (const auto* slider = std::get_if<SliderJointComponent>(&a))
				return slider->Axis != std::get<SliderJointComponent>(b).Axis;
			if (const auto* swingTwist = std::get_if<SwingTwistJointComponent>(&a))
			{
				const auto& other = std::get<SwingTwistJointComponent>(b);
				return swingTwist->TwistAxis != other.TwistAxis || swingTwist->SwingAxis != other.SwingAxis;
			}
			return false;
		}

		// A unit vector perpendicular to `axis`, the same for the same axis.
		glm::vec3 Perpendicular(const glm::vec3& axis)
		{
			const glm::vec3 a = glm::abs(axis);
			glm::vec3 basis(1.0f, 0.0f, 0.0f);
			if (a.y <= a.x && a.y <= a.z)
				basis = glm::vec3(0.0f, 1.0f, 0.0f);
			else if (a.z <= a.x && a.z <= a.y)
				basis = glm::vec3(0.0f, 0.0f, 1.0f);
			return glm::normalize(glm::cross(axis, basis));
		}

		// `secondary` made perpendicular to `primary` (both unit length), or a fixed perpendicular.
		glm::vec3 Orthogonalize(const glm::vec3& primary, const glm::vec3& secondary)
		{
			const glm::vec3 projected = secondary - glm::dot(secondary, primary) * primary;
			const float length = glm::length(projected);
			return length > 1.0e-4f ? projected / length : Perpendicular(primary);
		}

		// The joint's primary and secondary axes in its entity's local space.
		std::pair<glm::vec3, glm::vec3> GetLocalAxes(const JointSnapshot& snapshot)
		{
			glm::vec3 primary(1.0f, 0.0f, 0.0f);
			glm::vec3 secondary(0.0f, 1.0f, 0.0f);
			if (const auto* hinge = std::get_if<HingeJointComponent>(&snapshot))
			{
				primary = glm::normalize(hinge->Axis);
				secondary = Perpendicular(primary);
			}
			else if (const auto* slider = std::get_if<SliderJointComponent>(&snapshot))
			{
				primary = glm::normalize(slider->Axis);
				secondary = Perpendicular(primary);
			}
			else if (const auto* swingTwist = std::get_if<SwingTwistJointComponent>(&snapshot))
			{
				primary = glm::normalize(swingTwist->TwistAxis);
				secondary = Orthogonalize(primary, swingTwist->SwingAxis);
			}
			return { primary, secondary };
		}

		glm::vec3 ToWorldPoint(const BodyPose& pose, const glm::vec3& local)
		{
			return pose.Position + pose.Rotation * (pose.Scale * local);
		}

		JPH::SpringSettings Spring(float frequency, float damping)
		{
			return JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping, std::max(0.0f, frequency), std::max(0.0f, damping));
		}

		// Limits, motors, springs and friction: values Jolt changes in place, without a rebuild.
		void ApplyTunables(JPH::TwoBodyConstraint& constraint, const JointSnapshot& snapshot, const JointFrames& frames)
		{
			if (const auto* hinge = std::get_if<HingeJointComponent>(&snapshot))
			{
				auto& joint = static_cast<JPH::HingeConstraint&>(constraint);
				const float minimum = hinge->UseLimits ? std::clamp(hinge->MinAngle, -180.0f, 0.0f) * DegreesToRadians : -JPH::JPH_PI;
				const float maximum = hinge->UseLimits ? std::clamp(hinge->MaxAngle, 0.0f, 180.0f) * DegreesToRadians : JPH::JPH_PI;
				joint.SetLimits(minimum, maximum);
				joint.SetMaxFrictionTorque(std::max(0.0f, hinge->FrictionTorque));
				JPH::MotorSettings& motor = joint.GetMotorSettings();
				if (hinge->UseMotor)
				{
					motor.SetTorqueLimit(std::max(0.0f, hinge->MotorMaxTorque));
					joint.SetMotorState(JPH::EMotorState::Velocity);
					joint.SetTargetAngularVelocity(hinge->MotorTargetVelocity * DegreesToRadians);
				}
				else if (hinge->UseSpring)
				{
					motor.mSpringSettings = Spring(hinge->SpringFrequency, hinge->SpringDamping);
					motor.SetTorqueLimit(FLT_MAX);
					joint.SetMotorState(JPH::EMotorState::Position);
					joint.SetTargetAngle(std::clamp(hinge->SpringTargetAngle, -180.0f, 180.0f) * DegreesToRadians);
				}
				else
					joint.SetMotorState(JPH::EMotorState::Off);
			}
			else if (const auto* slider = std::get_if<SliderJointComponent>(&snapshot))
			{
				auto& joint = static_cast<JPH::SliderConstraint&>(constraint);
				if (slider->UseLimits)
					joint.SetLimits(std::min(0.0f, slider->MinDistance), std::max(0.0f, slider->MaxDistance));
				else
					joint.SetLimits(-FLT_MAX, FLT_MAX);
				joint.SetMaxFrictionForce(std::max(0.0f, slider->FrictionForce));
				if (slider->UseMotor)
				{
					joint.GetMotorSettings().SetForceLimit(std::max(0.0f, slider->MotorMaxForce));
					joint.SetMotorState(JPH::EMotorState::Velocity);
					joint.SetTargetVelocity(slider->MotorTargetVelocity);
				}
				else
					joint.SetMotorState(JPH::EMotorState::Off);
			}
			else if (const auto* distance = std::get_if<DistanceJointComponent>(&snapshot))
			{
				auto& joint = static_cast<JPH::DistanceConstraint&>(constraint);
				const float minimum = distance->MinDistance < 0.0f ? frames.InitialDistance : distance->MinDistance;
				const float maximum = distance->MaxDistance < 0.0f ? frames.InitialDistance : distance->MaxDistance;
				joint.SetDistance(std::min(minimum, maximum), std::max(minimum, maximum));
				joint.SetLimitsSpringSettings(Spring(distance->SpringFrequency, distance->SpringDamping));
			}
			else if (const auto* swingTwist = std::get_if<SwingTwistJointComponent>(&snapshot))
			{
				auto& joint = static_cast<JPH::SwingTwistConstraint&>(constraint);
				joint.SetNormalHalfConeAngle(std::clamp(swingTwist->NormalConeAngle, 0.0f, 180.0f) * DegreesToRadians);
				joint.SetPlaneHalfConeAngle(std::clamp(swingTwist->PlaneConeAngle, 0.0f, 180.0f) * DegreesToRadians);
				// Jolt asserts min <= max after each setter: move the bound that keeps the range valid first.
				const float twistMin = std::clamp(swingTwist->TwistMinAngle, -180.0f, 180.0f) * DegreesToRadians;
				const float twistMax = std::max(twistMin, std::clamp(swingTwist->TwistMaxAngle, -180.0f, 180.0f) * DegreesToRadians);
				if (twistMin > joint.GetTwistMaxAngle())
				{
					joint.SetTwistMaxAngle(twistMax);
					joint.SetTwistMinAngle(twistMin);
				}
				else
				{
					joint.SetTwistMinAngle(twistMin);
					joint.SetTwistMaxAngle(twistMax);
				}
				joint.SetMaxFrictionTorque(std::max(0.0f, swingTwist->FrictionTorque));
			}
		}

		// The constraint in world space, from the bodies' poses and the joint's frames.
		JPH::Ref<JPH::TwoBodyConstraintSettings> MakeSettings(const JointSnapshot& snapshot, const BodyPose& ownPose, const JointFrames& frames, const std::optional<BodyPose>& connectedPose)
		{
			const JointSettings& common = GetSettings(snapshot);
			const auto [localPrimary, localSecondary] = GetLocalAxes(snapshot);
			// Jolt measures body 2 relative to body 1: the joint's own body is body 2, so angles, positions and
			// motors are those of the joint's entity relative to what it is connected to (Unity's sign).
			const glm::vec3 point2 = ToWorldPoint(ownPose, common.Anchor);
			const glm::vec3 axis2 = glm::normalize(ownPose.Rotation * localPrimary);
			const glm::vec3 normal2 = glm::normalize(ownPose.Rotation * localSecondary);
			const glm::vec3 point1 = connectedPose ? connectedPose->Position + connectedPose->Rotation * frames.ConnectedPoint : frames.ConnectedPoint;
			const glm::vec3 axis1 = glm::normalize(connectedPose ? connectedPose->Rotation * frames.ConnectedAxis : frames.ConnectedAxis);
			const glm::vec3 normal1 = glm::normalize(connectedPose ? connectedPose->Rotation * frames.ConnectedNormal : frames.ConnectedNormal);

			switch (snapshot.index())
			{
				case static_cast<size_t>(JointType::Fixed):
				{
					JPH::Ref<JPH::FixedConstraintSettings> settings = new JPH::FixedConstraintSettings();
					settings->mSpace = JPH::EConstraintSpace::WorldSpace;
					settings->mPoint1 = ToJoltR(point1);
					settings->mAxisX1 = ToJolt(axis1);
					settings->mAxisY1 = ToJolt(normal1);
					settings->mPoint2 = ToJoltR(point2);
					settings->mAxisX2 = ToJolt(axis2);
					settings->mAxisY2 = ToJolt(normal2);
					return JPH::Ref<JPH::TwoBodyConstraintSettings>(settings.GetPtr());
				}
				case static_cast<size_t>(JointType::Hinge):
				{
					JPH::Ref<JPH::HingeConstraintSettings> settings = new JPH::HingeConstraintSettings();
					settings->mSpace = JPH::EConstraintSpace::WorldSpace;
					settings->mPoint1 = ToJoltR(point1);
					settings->mHingeAxis1 = ToJolt(axis1);
					settings->mNormalAxis1 = ToJolt(normal1);
					settings->mPoint2 = ToJoltR(point2);
					settings->mHingeAxis2 = ToJolt(axis2);
					settings->mNormalAxis2 = ToJolt(normal2);
					// A valid motor from the start: SetMotorState asserts on invalid settings.
					settings->mMotorSettings = JPH::MotorSettings(2.0f, 1.0f, FLT_MAX, FLT_MAX);
					return JPH::Ref<JPH::TwoBodyConstraintSettings>(settings.GetPtr());
				}
				case static_cast<size_t>(JointType::Slider):
				{
					JPH::Ref<JPH::SliderConstraintSettings> settings = new JPH::SliderConstraintSettings();
					settings->mSpace = JPH::EConstraintSpace::WorldSpace;
					settings->mPoint1 = ToJoltR(point1);
					settings->mSliderAxis1 = ToJolt(axis1);
					settings->mNormalAxis1 = ToJolt(normal1);
					settings->mPoint2 = ToJoltR(point2);
					settings->mSliderAxis2 = ToJolt(axis2);
					settings->mNormalAxis2 = ToJolt(normal2);
					settings->mMotorSettings = JPH::MotorSettings(2.0f, 1.0f, FLT_MAX, FLT_MAX);
					return JPH::Ref<JPH::TwoBodyConstraintSettings>(settings.GetPtr());
				}
				case static_cast<size_t>(JointType::Distance):
				{
					JPH::Ref<JPH::DistanceConstraintSettings> settings = new JPH::DistanceConstraintSettings();
					settings->mSpace = JPH::EConstraintSpace::WorldSpace;
					settings->mPoint1 = ToJoltR(point1);
					settings->mPoint2 = ToJoltR(point2);
					settings->mMinDistance = frames.InitialDistance;
					settings->mMaxDistance = frames.InitialDistance;
					return JPH::Ref<JPH::TwoBodyConstraintSettings>(settings.GetPtr());
				}
				case static_cast<size_t>(JointType::Point):
				{
					JPH::Ref<JPH::PointConstraintSettings> settings = new JPH::PointConstraintSettings();
					settings->mSpace = JPH::EConstraintSpace::WorldSpace;
					settings->mPoint1 = ToJoltR(point1);
					settings->mPoint2 = ToJoltR(point2);
					return JPH::Ref<JPH::TwoBodyConstraintSettings>(settings.GetPtr());
				}
				case static_cast<size_t>(JointType::SwingTwist):
				{
					JPH::Ref<JPH::SwingTwistConstraintSettings> settings = new JPH::SwingTwistConstraintSettings();
					settings->mSpace = JPH::EConstraintSpace::WorldSpace;
					settings->mPosition1 = ToJoltR(point1);
					settings->mTwistAxis1 = ToJolt(axis1);
					settings->mPlaneAxis1 = ToJolt(normal1);
					settings->mPosition2 = ToJoltR(point2);
					settings->mTwistAxis2 = ToJolt(axis2);
					settings->mPlaneAxis2 = ToJolt(normal2);
					// The limits from the start (ApplyTunables keeps them up to date).
					const auto& joint = std::get<SwingTwistJointComponent>(snapshot);
					settings->mNormalHalfConeAngle = std::clamp(joint.NormalConeAngle, 0.0f, 180.0f) * DegreesToRadians;
					settings->mPlaneHalfConeAngle = std::clamp(joint.PlaneConeAngle, 0.0f, 180.0f) * DegreesToRadians;
					settings->mTwistMinAngle = std::clamp(joint.TwistMinAngle, -180.0f, 180.0f) * DegreesToRadians;
					settings->mTwistMaxAngle = std::max(settings->mTwistMinAngle, std::clamp(joint.TwistMaxAngle, -180.0f, 180.0f) * DegreesToRadians);
					return JPH::Ref<JPH::TwoBodyConstraintSettings>(settings.GetPtr());
				}
				default: break;
			}
			return nullptr;
		}

		float Square(float value)
		{
			return value * value;
		}

		// The magnitudes of the linear and angular impulses the constraint applied in the last step.
		std::pair<float, float> GetLambdas(const JPH::TwoBodyConstraint& constraint, JointType type)
		{
			switch (type)
			{
				case JointType::Fixed:
				{
					const auto& joint = static_cast<const JPH::FixedConstraint&>(constraint);
					return { joint.GetTotalLambdaPosition().Length(), joint.GetTotalLambdaRotation().Length() };
				}
				case JointType::Hinge:
				{
					const auto& joint = static_cast<const JPH::HingeConstraint&>(constraint);
					const JPH::Vector<2> rotation = joint.GetTotalLambdaRotation();
					return { joint.GetTotalLambdaPosition().Length(), std::sqrt(Square(rotation[0]) + Square(rotation[1]) + Square(joint.GetTotalLambdaRotationLimits()) + Square(joint.GetTotalLambdaMotor())) };
				}
				case JointType::Slider:
				{
					const auto& joint = static_cast<const JPH::SliderConstraint&>(constraint);
					const JPH::Vector<2> position = joint.GetTotalLambdaPosition();
					return { std::sqrt(Square(position[0]) + Square(position[1]) + Square(joint.GetTotalLambdaPositionLimits()) + Square(joint.GetTotalLambdaMotor())), joint.GetTotalLambdaRotation().Length() };
				}
				case JointType::Distance:
					return { std::abs(static_cast<const JPH::DistanceConstraint&>(constraint).GetTotalLambdaPosition()), 0.0f };
				case JointType::Point:
					return { static_cast<const JPH::PointConstraint&>(constraint).GetTotalLambdaPosition().Length(), 0.0f };
				case JointType::SwingTwist:
				{
					const auto& joint = static_cast<const JPH::SwingTwistConstraint&>(constraint);
					return { joint.GetTotalLambdaPosition().Length(), std::sqrt(Square(joint.GetTotalLambdaTwist()) + Square(joint.GetTotalLambdaSwingY()) + Square(joint.GetTotalLambdaSwingZ()) + joint.GetTotalLambdaMotor().LengthSq()) };
				}
			}
			return { 0.0f, 0.0f };
		}

	}

	std::string_view JointTypeToComponentName(JointType type)
	{
		switch (type)
		{
			case JointType::Fixed: return "FixedJoint";
			case JointType::Hinge: return "HingeJoint";
			case JointType::Slider: return "SliderJoint";
			case JointType::Distance: return "DistanceJoint";
			case JointType::Point: return "PointJoint";
			case JointType::SwingTwist: return "SwingTwistJoint";
		}
		return "FixedJoint";
	}

	uint64_t JoltJointCollisionFilter::MakeKey(uint32_t bodyA, uint32_t bodyB)
	{
		const uint32_t low = std::min(bodyA, bodyB);
		const uint32_t high = std::max(bodyA, bodyB);
		return (static_cast<uint64_t>(high) << 32) | low;
	}

	bool JoltJointCollisionFilter::CanCollide(const JPH::CollisionGroup& group1, const JPH::CollisionGroup& group2) const
	{
		// Read-only during a step: the main thread changes pairs only between steps.
		return !m_Pairs.contains(MakeKey(group1.GetGroupID(), group2.GetGroupID()));
	}

	void JoltJointCollisionFilter::AddPair(uint32_t bodyA, uint32_t bodyB)
	{
		m_Pairs[MakeKey(bodyA, bodyB)]++;
	}

	void JoltJointCollisionFilter::RemovePair(uint32_t bodyA, uint32_t bodyB)
	{
		auto it = m_Pairs.find(MakeKey(bodyA, bodyB));
		if (it != m_Pairs.end() && --it->second == 0)
			m_Pairs.erase(it);
	}

	void JoltScene::SyncJoints()
	{
		MP_PROFILE_FUNCTION();

		entt::registry& registry = SceneRef.GetRegistry();
		// Joints whose component or entity went away.
		for (auto it = Joints.begin(); it != Joints.end();)
		{
			JointRecord& record = it->second;
			JointSnapshot unused;
			const bool exists = registry.valid(record.Handle) && registry.get<IDComponent>(record.Handle).ID == record.Entity && ReadJoint(registry, record.Handle, record.Type, unused);
			if (exists)
			{
				++it;
				continue;
			}
			RemoveConstraint(record);
			it = Joints.erase(it);
		}

		// New joints: only entities with joint components are visited.
		auto track = [&](entt::entity entity, JointType type) {
			const UUID id = registry.get<IDComponent>(entity).ID;
			auto [it, inserted] = Joints.try_emplace({ id, type });
			if (inserted)
			{
				it->second.Entity = id;
				it->second.Handle = entity;
				it->second.Type = type;
			}
		};
		for (entt::entity entity : registry.view<FixedJointComponent>())
			track(entity, JointType::Fixed);
		for (entt::entity entity : registry.view<HingeJointComponent>())
			track(entity, JointType::Hinge);
		for (entt::entity entity : registry.view<SliderJointComponent>())
			track(entity, JointType::Slider);
		for (entt::entity entity : registry.view<DistanceJointComponent>())
			track(entity, JointType::Distance);
		for (entt::entity entity : registry.view<PointJointComponent>())
			track(entity, JointType::Point);
		for (entt::entity entity : registry.view<SwingTwistJointComponent>())
			track(entity, JointType::SwingTwist);

		for (auto& [key, record] : Joints)
			SyncJoint(record);
	}

	void JoltScene::SyncJoint(JointRecord& record)
	{
		if (record.Broken)
			return;
		const entt::registry& registry = SceneRef.GetRegistry();
		JointSnapshot current;
		if (!ReadJoint(registry, record.Handle, record.Type, current))
			return;
		const JointSettings& settings = GetSettings(current);

		// The joint entity's own rigidbody.
		BodyRecord* first = FindRecord(record.Entity);
		const bool hasOwnBody = first != nullptr && first->Type == RecordType::Rigidbody && first->Main.IsValid();
		// The connected entity's own body, or the world.
		BodyRecord* second = nullptr;
		bool usable = hasOwnBody;
		if (!hasOwnBody && !registry.all_of<RigidbodyComponent>(record.Handle) && Entity(record.Handle, &SceneRef).IsActiveInHierarchy())
			WarnOnce(record.Entity, PhysicsWarning::JointWithoutRigidbody, fmt::format("its {} needs a Rigidbody on the same entity; the joint does nothing", JointTypeToComponentName(record.Type)));
		if (settings.ConnectedBody.IsValid())
		{
			const Entity connected = GetEntity(settings.ConnectedBody);
			if (!connected)
				WarnOnce(record.Entity, PhysicsWarning::JointConnectedMissing, fmt::format("its {} is connected to entity {}, which does not exist; it holds on to the world", JointTypeToComponentName(record.Type), settings.ConnectedBody));
			else if (settings.ConnectedBody == record.Entity)
			{
				WarnOnce(record.Entity, PhysicsWarning::JointConnectedSelf, fmt::format("its {} is connected to its own body; the joint does nothing", JointTypeToComponentName(record.Type)));
				usable = false;
			}
			else
			{
				second = FindRecord(settings.ConnectedBody);
				// An inactive connected entity (or one without a body of its own) pauses the joint. Only the
				// inactive one is expected (it comes back when it is enabled again): the other is reported.
				if (second == nullptr || second->Type == RecordType::Character || !second->Main.IsValid())
				{
					if (connected.IsActiveInHierarchy())
					{
						const std::string_view reason = second != nullptr && second->Type == RecordType::Character ? "a CharacterController, which joints cannot hold" : "no body of its own (a Rigidbody, or colliders not under one)";
						WarnOnce(record.Entity, PhysicsWarning::JointConnectedNoBody,
							fmt::format("its {} is connected to '{}', which has {}; the joint does nothing", JointTypeToComponentName(record.Type), connected.GetName(), reason));
					}
					second = nullptr;
					usable = false;
				}
			}
		}

		const Result<void> valid = ValidateJoint(current);
		if (valid.IsError())
		{
			WarnOnce(record.Entity, PhysicsWarning::JointInvalid, fmt::format("its {} is not simulated: {}", JointTypeToComponentName(record.Type), valid.GetError()));
			usable = false;
		}
		// Frame edits re-anchor the joint, also when they happen while it is paused.
		const bool framesChanged = !record.HasSnapshot || FramesDiffer(record.Snapshot, current);
		if (framesChanged)
			record.HasFrames = false;
		if (!usable)
		{
			RemoveConstraint(record);
			record.Snapshot = current;
			record.HasSnapshot = true;
			return;
		}

		const uint32_t ownBody = first->Main.ID.GetIndexAndSequenceNumber();
		const bool hasConnectedBody = second != nullptr;
		const uint32_t connectedBody = hasConnectedBody ? second->Main.ID.GetIndexAndSequenceNumber() : 0;
		const bool bodiesChanged = record.Constraint == nullptr || record.OwnBody != ownBody || record.HasConnectedBody != hasConnectedBody || (hasConnectedBody && record.ConnectedBodyID != connectedBody);
		// EnableCollision only changes the collision pair: the constraint is made again with the frames it has.
		const bool collisionChanged = record.CollisionEnabled != settings.EnableCollision;
		JPH::BodyInterface& bodies = GetBodyInterface();
		if (framesChanged || bodiesChanged || collisionChanged)
		{
			RemoveConstraint(record);
			BodyPose ownPose;
			JPH::RVec3 position;
			JPH::Quat rotation;
			bodies.GetPositionAndRotation(first->Main.ID, position, rotation);
			ownPose = { FromJolt(position), glm::normalize(FromJolt(rotation)), first->CachedScale };
			std::optional<BodyPose> connectedPose;
			if (second != nullptr)
			{
				bodies.GetPositionAndRotation(second->Main.ID, position, rotation);
				connectedPose = BodyPose{ FromJolt(position), glm::normalize(FromJolt(rotation)), second->CachedScale };
			}
			// Frames are remade when their space changed: another connected entity, or the world instead of a
			// body (the connected entity was destroyed: the joint holds on where it is).
			if (framesChanged || !record.HasFrames || record.FramesConnectedEntity != settings.ConnectedBody || record.FramesInWorld != !connectedPose.has_value())
			{
				// The connected frame is where the own one is now: the joint starts satisfied.
				const auto [localPrimary, localSecondary] = GetLocalAxes(current);
				const glm::vec3 ownPoint = ToWorldPoint(ownPose, settings.Anchor);
				const glm::vec3 axis = glm::normalize(ownPose.Rotation * localPrimary);
				const glm::vec3 normal = glm::normalize(ownPose.Rotation * localSecondary);
				glm::vec3 connectedPoint = ownPoint;
				if (!settings.AutoConfigureConnectedAnchor)
					connectedPoint = connectedPose ? ToWorldPoint(*connectedPose, settings.ConnectedAnchor) : settings.ConnectedAnchor;
				const glm::quat connectedInverse = connectedPose ? glm::inverse(connectedPose->Rotation) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
				record.Frames.ConnectedPoint = connectedPose ? connectedInverse * (connectedPoint - connectedPose->Position) : connectedPoint;
				record.Frames.ConnectedAxis = connectedInverse * axis;
				record.Frames.ConnectedNormal = connectedInverse * normal;
				record.Frames.InitialDistance = glm::length(connectedPoint - ownPoint);
				record.FramesConnectedEntity = settings.ConnectedBody;
				record.FramesInWorld = !connectedPose.has_value();
				record.HasFrames = true;
			}

			JPH::Ref<JPH::TwoBodyConstraintSettings> constraintSettings = MakeSettings(current, ownPose, record.Frames, connectedPose);
			const JPH::BodyLockInterfaceNoLock& locks = System->GetBodyLockInterfaceNoLock();
			JPH::Body* ownJolt = locks.TryGetBody(first->Main.ID);
			JPH::Body* connectedJolt = second != nullptr ? locks.TryGetBody(second->Main.ID) : &JPH::Body::sFixedToWorld;
			if (constraintSettings == nullptr || ownJolt == nullptr || connectedJolt == nullptr)
				return;
			// The connected body (or the world) is Jolt's body 1 (see MakeSettings).
			record.Constraint = static_cast<JPH::TwoBodyConstraint*>(constraintSettings->Create(*connectedJolt, *ownJolt));
			ApplyTunables(*record.Constraint, current, record.Frames);
			System->AddConstraint(record.Constraint);
			record.OwnBody = ownBody;
			record.ConnectedBodyID = connectedBody;
			record.HasConnectedBody = hasConnectedBody;
			record.CollisionEnabled = settings.EnableCollision;
			if (!settings.EnableCollision && second != nullptr)
			{
				if (JointFilter == nullptr)
					JointFilter = new JoltJointCollisionFilter();
				bodies.SetCollisionGroup(first->Main.ID, JPH::CollisionGroup(JointFilter, ownBody, 0));
				bodies.SetCollisionGroup(second->Main.ID, JPH::CollisionGroup(JointFilter, connectedBody, 0));
				JointFilter->AddPair(ownBody, connectedBody);
				record.CollisionPair = true;
			}
		}
		else if (current != record.Snapshot)
			ApplyTunables(*record.Constraint, current, record.Frames);
		else
			return;

		record.Snapshot = current;
		record.HasSnapshot = true;
		// A changed motor or limit acts on sleeping bodies too.
		for (BodyRecord* body : { first, second })
		{
			if (body != nullptr && body->Kind != BodyKind::Static)
				bodies.ActivateBody(body->Main.ID);
		}
	}

	void JoltScene::CheckJointBreaks(float fixedTimestep)
	{
		if (fixedTimestep <= 0.0f)
			return;
		for (auto& [key, record] : Joints)
		{
			if (record.Constraint == nullptr || record.Broken || !record.HasSnapshot)
				continue;
			const JointSettings& settings = GetSettings(record.Snapshot);
			if (settings.BreakForce <= 0.0f && settings.BreakTorque <= 0.0f)
				continue;
			const auto [linear, angular] = GetLambdas(*record.Constraint, record.Type);
			const float force = linear / fixedTimestep;
			const float torque = angular / fixedTimestep;
			if ((settings.BreakForce > 0.0f && force > settings.BreakForce) || (settings.BreakTorque > 0.0f && torque > settings.BreakTorque))
			{
				RemoveConstraint(record);
				record.Broken = true;
				PendingBreaks.push_back({ record.Entity, record.Type, settings.ConnectedBody, force, torque });
			}
		}
	}

	void JoltScene::DispatchJointBreaks()
	{
		if (PendingBreaks.empty())
			return;
		std::vector<PendingJointBreak> breaks;
		breaks.swap(PendingBreaks);
		// Handlers may add or remove handlers: call a copy.
		const std::vector<IPhysicsContactHandler*> handlers = Handlers;
		for (const PendingJointBreak& broken : breaks)
		{
			JointBreakEvent event;
			event.JointEntity = GetEntity(broken.Entity);
			event.Type = broken.Type;
			event.ConnectedEntity = broken.Connected.IsValid() ? GetEntity(broken.Connected) : Entity();
			event.Force = broken.Force;
			event.Torque = broken.Torque;
			if (!event.JointEntity)
				continue;
			for (IPhysicsContactHandler* handler : handlers)
			{
				if (std::find(Handlers.begin(), Handlers.end(), handler) != Handlers.end())
					handler->OnJointBreak(event);
			}
		}
		// Like Unity, a broken joint's component goes away.
		for (const PendingJointBreak& broken : breaks)
		{
			const Entity entity = GetEntity(broken.Entity);
			const ComponentInfo* info = ComponentRegistry::Find(JointTypeToComponentName(broken.Type));
			auto it = Joints.find({ broken.Entity, broken.Type });
			if (!entity || info == nullptr || it == Joints.end() || !it->second.Broken || !info->Has(SceneRef.GetRegistry(), entity.GetHandle()))
				continue;
			if (Result<void> removed = SceneRef.RemoveComponent(entity, *info); removed.IsError())
				MP_CORE_WARN("Physics: '{}': the broken {} could not be removed: {}", entity.GetName(), info->Name, removed.GetError());
		}
	}

	void JoltScene::DetachJointsOfBody(JPH::BodyID body)
	{
		if (body.IsInvalid())
			return;
		const uint32_t key = body.GetIndexAndSequenceNumber();
		for (auto& [jointKey, record] : Joints)
		{
			if (record.Constraint != nullptr && (record.OwnBody == key || (record.HasConnectedBody && record.ConnectedBodyID == key)))
				RemoveConstraint(record);
		}
	}

	void JoltScene::RemoveConstraint(JointRecord& record)
	{
		if (record.Constraint == nullptr)
			return;
		System->RemoveConstraint(record.Constraint);
		record.Constraint = nullptr;
		if (record.CollisionPair && JointFilter != nullptr)
			JointFilter->RemovePair(record.OwnBody, record.ConnectedBodyID);
		record.CollisionPair = false;
	}

	void JoltScene::RemoveAllJoints()
	{
		for (auto& [key, record] : Joints)
			RemoveConstraint(record);
		Joints.clear();
		PendingBreaks.clear();
	}

	std::optional<JointState> PhysicsScene::GetJointState(Entity entity, JointType type) const
	{
		JoltScene& jolt = *m_Scene;
		jolt.AssertMainThread();
		if (!entity || entity.GetScene() != &jolt.SceneRef)
			return std::nullopt;
		JointSnapshot snapshot;
		if (!ReadJoint(jolt.SceneRef.GetRegistry(), entity.GetHandle(), type, snapshot))
			return std::nullopt;
		JointState state;
		auto it = jolt.Joints.find({ entity.GetUUID(), type });
		if (it == jolt.Joints.end() || it->second.Constraint == nullptr)
			return state;
		const JointRecord& record = it->second;
		const JPH::TwoBodyConstraint& constraint = *record.Constraint;
		state.Connected = true;
		const auto [linear, angular] = GetLambdas(constraint, type);
		const float step = jolt.LastFixedTimestep > 0.0f ? jolt.LastFixedTimestep : 1.0f / 60.0f;
		state.Force = linear / step;
		state.Torque = angular / step;
		if (type == JointType::Hinge)
			state.Angle = static_cast<const JPH::HingeConstraint&>(constraint).GetCurrentAngle() / DegreesToRadians;
		else if (type == JointType::Slider)
			state.Position = static_cast<const JPH::SliderConstraint&>(constraint).GetCurrentPosition();
		else if (type == JointType::Distance)
		{
			const JPH::RMat44 world1 = constraint.GetBody1()->GetCenterOfMassTransform() * constraint.GetConstraintToBody1Matrix();
			const JPH::RMat44 world2 = constraint.GetBody2()->GetCenterOfMassTransform() * constraint.GetConstraintToBody2Matrix();
			state.Position = static_cast<float>((world2.GetTranslation() - world1.GetTranslation()).Length());
		}
		return state;
	}

	uint32_t PhysicsScene::GetJointCount() const
	{
		uint32_t count = 0;
		for (const auto& [key, record] : m_Scene->Joints)
		{
			if (record.Constraint != nullptr)
				count++;
		}
		return count;
	}

}
