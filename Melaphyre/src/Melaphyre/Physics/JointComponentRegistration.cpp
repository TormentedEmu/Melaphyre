#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <span>
#include <string>
#include <string_view>

// The joint components' reflection (Docs/Design/Joints.md §2) and their methods for scripting, C# and remote
// control. Registered from RegisterAllComponents(); the methods read the running PhysicsScene.

namespace Melaphyre {

	namespace {

		constexpr double Large = 1000000000.0;

		// A member of JointSettings as a member of the joint component T (what ComponentBuilder<T> takes).
		template<typename T, typename M>
		M T::* Inherited(M JointSettings::* member)
		{
			return static_cast<M T::*>(member);
		}

		template<typename T>
		void AddCommonFields(ComponentBuilder<T>& builder)
		{
			builder.Field("ConnectedBody", Inherited<T>(&JointSettings::ConnectedBody)).Entity().Tooltip("An entity with a Rigidbody; empty = the world");
			builder.Field("Anchor", Inherited<T>(&JointSettings::Anchor)).Tooltip("Where the joint attaches, in this entity's local space");
			builder.Field("AutoConfigureConnectedAnchor", Inherited<T>(&JointSettings::AutoConfigureConnectedAnchor)).Tooltip("The connected body's anchor is where Anchor is when the joint starts");
			builder.Field("ConnectedAnchor", Inherited<T>(&JointSettings::ConnectedAnchor)).Tooltip("The connected body's anchor in its local space (world space for the world), when not configured automatically");
			builder.Field("BreakForce", Inherited<T>(&JointSettings::BreakForce)).Range(0.0, Large).Tooltip("Newtons that break the joint; 0 = unbreakable");
			builder.Field("BreakTorque", Inherited<T>(&JointSettings::BreakTorque)).Range(0.0, Large).Tooltip("Newton metres that break the joint; 0 = unbreakable");
			builder.Field("EnableCollision", Inherited<T>(&JointSettings::EnableCollision)).Tooltip("Whether the two bodies still collide with each other");
		}

		using Arguments = std::span<const Value>;

		struct JointCall
		{
			PhysicsScene* Physics = nullptr;
			JointState State;
		};

		Result<JointCall> PrepareJointCall(Scene& scene, entt::entity entity, Arguments arguments, JointType type, std::string_view method)
		{
			const std::string name = fmt::format("{}.{}", JointTypeToComponentName(type), method);
			PhysicsScene* physics = PhysicsScene::Get(scene);
			if (physics == nullptr)
				return Error("{} requires a running scene with physics", name);
			const Entity handle(entity, &scene);
			if (!scene.IsValid(handle))
				return Error("{}: the entity is not valid", name);
			for (const Value& argument : arguments)
			{
				if (argument.GetType() != ValueType::None)
					return Error("{} takes no arguments", name);
			}
			std::optional<JointState> state = physics->GetJointState(handle, type);
			if (!state)
				return Error("{}: the entity has no {}", name, JointTypeToComponentName(type));
			return JointCall{ physics, *state };
		}

		template<JointType Type>
		Result<Value> InvokeIsConnected(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<JointCall> call = PrepareJointCall(scene, entity, arguments, Type, "IsConnected");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Bool(call->State.Connected);
		}

		template<JointType Type>
		Result<Value> InvokeGetForce(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<JointCall> call = PrepareJointCall(scene, entity, arguments, Type, "GetForce");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Float(call->State.Force);
		}

		template<JointType Type>
		Result<Value> InvokeGetTorque(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<JointCall> call = PrepareJointCall(scene, entity, arguments, Type, "GetTorque");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Float(call->State.Torque);
		}

		Result<Value> InvokeGetAngle(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<JointCall> call = PrepareJointCall(scene, entity, arguments, JointType::Hinge, "GetAngle");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Float(call->State.Angle);
		}

		Result<Value> InvokeGetPosition(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<JointCall> call = PrepareJointCall(scene, entity, arguments, JointType::Slider, "GetPosition");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Float(call->State.Position);
		}

		Result<Value> InvokeGetDistance(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<JointCall> call = PrepareJointCall(scene, entity, arguments, JointType::Distance, "GetDistance");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Float(call->State.Position);
		}

		MethodInfo MakeMethod(std::string name, std::string description, ValueType returnType, decltype(MethodInfo::Invoke) invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			return method;
		}

		template<JointType Type>
		void AddCommonMethods(ComponentInfo& info)
		{
			info.Methods.push_back(MakeMethod("IsConnected", "Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step).", ValueType::Bool, InvokeIsConnected<Type>));
			info.Methods.push_back(MakeMethod("GetForce", "The force (N) the joint applied in the last physics step: what BreakForce is compared with.", ValueType::Float, InvokeGetForce<Type>));
			info.Methods.push_back(MakeMethod("GetTorque", "The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with.", ValueType::Float, InvokeGetTorque<Type>));
		}

	}

	void RegisterJointComponents()
	{
		{
			ComponentBuilder<FixedJointComponent> builder("FixedJoint", "Physics", "Glues this rigidbody to another one (or to the world).");
			builder.DisplayName("Fixed Joint");
			AddCommonFields(builder);
			ComponentInfo& info = builder.Register();
			AddCommonMethods<JointType::Fixed>(info);
		}
		{
			ComponentBuilder<HingeJointComponent> builder("HingeJoint", "Physics", "Lets this rigidbody rotate about one axis only: doors, wheels, levers.");
			builder.DisplayName("Hinge Joint");
			AddCommonFields(builder);
			builder.Field("Axis", &HingeJointComponent::Axis).Tooltip("The rotation axis in local space");
			builder.Field("UseLimits", &HingeJointComponent::UseLimits).Group("Limits").GroupToggle();
			builder.Field("MinAngle", &HingeJointComponent::MinAngle).Range(-180.0, 0.0).Group("Limits").Tooltip("Degrees from the start orientation");
			builder.Field("MaxAngle", &HingeJointComponent::MaxAngle).Range(0.0, 180.0).Group("Limits");
			builder.Field("UseMotor", &HingeJointComponent::UseMotor).Group("Motor").GroupToggle();
			builder.Field("MotorTargetVelocity", &HingeJointComponent::MotorTargetVelocity).Range(-Large, Large).Group("Motor").Tooltip("Degrees per second");
			builder.Field("MotorMaxTorque", &HingeJointComponent::MotorMaxTorque).Range(0.0, Large).Group("Motor").Tooltip("Newton metres");
			builder.Field("UseSpring", &HingeJointComponent::UseSpring).Group("Spring").GroupToggle();
			builder.Field("SpringTargetAngle", &HingeJointComponent::SpringTargetAngle).Range(-180.0, 180.0).Group("Spring").Tooltip("The angle the spring pulls towards (when the motor is off)");
			builder.Field("SpringFrequency", &HingeJointComponent::SpringFrequency).Range(0.0, 1000.0).Group("Spring").Tooltip("Hertz");
			builder.Field("SpringDamping", &HingeJointComponent::SpringDamping).Range(0.0, 100.0).Group("Spring").Tooltip("1 = critically damped");
			builder.Field("FrictionTorque", &HingeJointComponent::FrictionTorque).Range(0.0, Large).Tooltip("Newton metres resisting rotation");
			ComponentInfo& info = builder.Register();
			AddCommonMethods<JointType::Hinge>(info);
			info.Methods.push_back(MakeMethod("GetAngle", "The current angle in degrees from the orientation the joint started in.", ValueType::Float, InvokeGetAngle));
		}
		{
			ComponentBuilder<SliderJointComponent> builder("SliderJoint", "Physics", "Lets this rigidbody move along one axis only: drawers, pistons, elevators.");
			builder.DisplayName("Slider Joint");
			AddCommonFields(builder);
			builder.Field("Axis", &SliderJointComponent::Axis).Tooltip("The movement axis in local space");
			builder.Field("UseLimits", &SliderJointComponent::UseLimits).Group("Limits").GroupToggle();
			builder.Field("MinDistance", &SliderJointComponent::MinDistance).Range(-Large, 0.0).Group("Limits").Tooltip("Metres from the start position");
			builder.Field("MaxDistance", &SliderJointComponent::MaxDistance).Range(0.0, Large).Group("Limits");
			builder.Field("UseMotor", &SliderJointComponent::UseMotor).Group("Motor").GroupToggle();
			builder.Field("MotorTargetVelocity", &SliderJointComponent::MotorTargetVelocity).Range(-Large, Large).Group("Motor").Tooltip("Metres per second");
			builder.Field("MotorMaxForce", &SliderJointComponent::MotorMaxForce).Range(0.0, Large).Group("Motor").Tooltip("Newtons");
			builder.Field("FrictionForce", &SliderJointComponent::FrictionForce).Range(0.0, Large).Tooltip("Newtons resisting movement");
			ComponentInfo& info = builder.Register();
			AddCommonMethods<JointType::Slider>(info);
			info.Methods.push_back(MakeMethod("GetPosition", "The current position along the axis in metres from the start.", ValueType::Float, InvokeGetPosition));
		}
		{
			ComponentBuilder<DistanceJointComponent> builder("DistanceJoint", "Physics", "Keeps the anchors of two bodies within a distance range: ropes, chains, rods, springs.");
			builder.DisplayName("Distance Joint");
			AddCommonFields(builder);
			builder.Field("MinDistance", &DistanceJointComponent::MinDistance).Range(-1.0, Large).Tooltip("Metres; negative = the distance when the joint starts");
			builder.Field("MaxDistance", &DistanceJointComponent::MaxDistance).Range(-1.0, Large).Tooltip("Metres; negative = the distance when the joint starts");
			builder.Field("SpringFrequency", &DistanceJointComponent::SpringFrequency).Range(0.0, 1000.0).Tooltip("Hertz; 0 = rigid limits");
			builder.Field("SpringDamping", &DistanceJointComponent::SpringDamping).Range(0.0, 100.0);
			ComponentInfo& info = builder.Register();
			AddCommonMethods<JointType::Distance>(info);
			info.Methods.push_back(MakeMethod("GetDistance", "The current distance between the anchors in metres.", ValueType::Float, InvokeGetDistance));
		}
		{
			ComponentBuilder<PointJointComponent> builder("PointJoint", "Physics", "A ball and socket: the anchors stay together, any rotation.");
			builder.DisplayName("Point Joint");
			AddCommonFields(builder);
			ComponentInfo& info = builder.Register();
			AddCommonMethods<JointType::Point>(info);
		}
		{
			ComponentBuilder<SwingTwistJointComponent> builder("SwingTwistJoint", "Physics", "Limits rotation to a cone and a twist range: shoulders, hips and other ragdoll joints.");
			builder.DisplayName("Swing Twist Joint");
			AddCommonFields(builder);
			builder.Field("TwistAxis", &SwingTwistJointComponent::TwistAxis).Tooltip("The limb's axis in local space");
			builder.Field("SwingAxis", &SwingTwistJointComponent::SwingAxis).Tooltip("A local axis perpendicular to TwistAxis: the plane cone's axis");
			builder.Field("NormalConeAngle", &SwingTwistJointComponent::NormalConeAngle).Range(0.0, 180.0).Tooltip("Half angle of the swing towards the normal (TwistAxis x SwingAxis), degrees");
			builder.Field("PlaneConeAngle", &SwingTwistJointComponent::PlaneConeAngle).Range(0.0, 180.0).Tooltip("Half angle of the swing in the plane, degrees");
			builder.Field("TwistMinAngle", &SwingTwistJointComponent::TwistMinAngle).Range(-180.0, 180.0).Tooltip("Degrees about TwistAxis");
			builder.Field("TwistMaxAngle", &SwingTwistJointComponent::TwistMaxAngle).Range(-180.0, 180.0);
			builder.Field("FrictionTorque", &SwingTwistJointComponent::FrictionTorque).Range(0.0, Large).Tooltip("Newton metres resisting rotation");
			ComponentInfo& info = builder.Register();
			AddCommonMethods<JointType::SwingTwist>(info);
		}
	}

}
