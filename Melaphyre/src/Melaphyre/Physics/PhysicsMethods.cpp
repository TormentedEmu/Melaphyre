#include "mppch.h"
#include "PhysicsMethods.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	namespace {

		using Arguments = std::span<const Value>;

		constexpr std::array<std::string_view, 4> ForceModeNames = { "Force", "Acceleration", "Impulse", "VelocityChange" };

		Result<PhysicsScene*> RequirePhysics(Scene& scene, entt::entity entity, std::string_view method)
		{
			PhysicsScene* physics = PhysicsScene::Get(scene);
			if (physics == nullptr)
				return Error("{} requires a running scene with physics", method);
			if (!scene.IsValid(Entity(entity, &scene)))
				return Error("{}: the entity is not valid", method);
			return physics;
		}

		Result<void> CheckArgumentCount(Arguments arguments, size_t minimum, size_t maximum, std::string_view method)
		{
			if (arguments.size() < minimum || arguments.size() > maximum)
			{
				if (minimum == maximum)
					return Error("{} takes {} argument(s), got {}", method, minimum, arguments.size());
				return Error("{} takes {} to {} arguments, got {}", method, minimum, maximum, arguments.size());
			}
			return {};
		}

		Result<glm::vec3> GetVector(Arguments arguments, size_t index, std::string_view method, std::string_view name)
		{
			Result<glm::vec3> vector = arguments[index].ToVec3();
			if (vector.IsError())
				return Error("{}: {}: {}", method, name, vector.GetError());
			if (!Math::IsFinite(*vector))
				return Error("{}: {} is not finite", method, name);
			return vector;
		}

		// Callers pass omitted trailing arguments as None (Lua and C# fill the method's parameter list).
		bool IsGiven(Arguments arguments, size_t index)
		{
			return index < arguments.size() && arguments[index].GetType() != ValueType::None;
		}

		// The optional force mode at `index`: a name or an index; Force when absent.
		Result<ForceMode> GetForceMode(Arguments arguments, size_t index, std::string_view method)
		{
			if (!IsGiven(arguments, index))
				return ForceMode::Force;
			const Value& mode = arguments[index];
			if (mode.GetType() == ValueType::String)
			{
				for (size_t i = 0; i < ForceModeNames.size(); i++)
				{
					if (ForceModeNames[i] == mode.GetString())
						return static_cast<ForceMode>(i);
				}
				return Error("{}: '{}' is not a force mode (Force, Acceleration, Impulse, VelocityChange)", method, mode.GetString());
			}
			Result<int64_t> number = mode.ToInt();
			if (number.IsError() || *number < 0 || *number >= static_cast<int64_t>(ForceModeNames.size()))
				return Error("{}: the force mode must be a name or an index from 0 to {}", method, ForceModeNames.size() - 1);
			return static_cast<ForceMode>(*number);
		}

		Result<Value> InvokeAddForce(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.AddForce";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 1, 2, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::vec3> force = GetVector(arguments, 0, Method, "force");
			if (force.IsError())
				return Error(force.GetError());
			Result<ForceMode> mode = GetForceMode(arguments, 1, Method);
			if (mode.IsError())
				return Error(mode.GetError());
			(*physics)->AddForce(Entity(entity, &scene), *force, *mode);
			return Value();
		}

		Result<Value> InvokeAddForceAtPosition(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.AddForceAtPosition";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 2, 3, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::vec3> force = GetVector(arguments, 0, Method, "force");
			if (force.IsError())
				return Error(force.GetError());
			Result<glm::vec3> position = GetVector(arguments, 1, Method, "position");
			if (position.IsError())
				return Error(position.GetError());
			Result<ForceMode> mode = GetForceMode(arguments, 2, Method);
			if (mode.IsError())
				return Error(mode.GetError());
			(*physics)->AddForceAtPosition(Entity(entity, &scene), *force, *position, *mode);
			return Value();
		}

		Result<Value> InvokeAddTorque(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.AddTorque";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 1, 2, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::vec3> torque = GetVector(arguments, 0, Method, "torque");
			if (torque.IsError())
				return Error(torque.GetError());
			Result<ForceMode> mode = GetForceMode(arguments, 1, Method);
			if (mode.IsError())
				return Error(mode.GetError());
			(*physics)->AddTorque(Entity(entity, &scene), *torque, *mode);
			return Value();
		}

		Result<Value> InvokeGetVelocity(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.GetVelocity";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			return Value::Vec3((*physics)->GetLinearVelocity(Entity(entity, &scene)));
		}

		Result<Value> InvokeSetVelocity(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.SetVelocity";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 1, 1, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::vec3> velocity = GetVector(arguments, 0, Method, "velocity");
			if (velocity.IsError())
				return Error(velocity.GetError());
			(*physics)->SetLinearVelocity(Entity(entity, &scene), *velocity);
			return Value();
		}

		Result<Value> InvokeGetAngularVelocity(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.GetAngularVelocity";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			return Value::Vec3((*physics)->GetAngularVelocity(Entity(entity, &scene)));
		}

		Result<Value> InvokeSetAngularVelocity(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.SetAngularVelocity";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 1, 1, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::vec3> velocity = GetVector(arguments, 0, Method, "velocity");
			if (velocity.IsError())
				return Error(velocity.GetError());
			(*physics)->SetAngularVelocity(Entity(entity, &scene), *velocity);
			return Value();
		}

		Result<Value> InvokeMovePosition(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.MovePosition";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 1, 1, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::vec3> position = GetVector(arguments, 0, Method, "position");
			if (position.IsError())
				return Error(position.GetError());
			(*physics)->MovePosition(Entity(entity, &scene), *position);
			return Value();
		}

		Result<Value> InvokeMoveRotation(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.MoveRotation";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 1, 1, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::quat> rotation = arguments[0].ToQuat();
			if (rotation.IsError())
				return Error("{}: rotation: {}", Method, rotation.GetError());
			if (!Math::IsFinite(*rotation))
				return Error("{}: the rotation is not finite", Method);
			(*physics)->MoveRotation(Entity(entity, &scene), *rotation);
			return Value();
		}

		Result<Value> InvokeSleep(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.Sleep";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			(*physics)->Sleep(Entity(entity, &scene));
			return Value();
		}

		Result<Value> InvokeWakeUp(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.WakeUp";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			(*physics)->WakeUp(Entity(entity, &scene));
			return Value();
		}

		Result<Value> InvokeIsSleeping(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Rigidbody.IsSleeping";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			return Value::Bool((*physics)->IsSleeping(Entity(entity, &scene)));
		}

		Result<Value> InvokeMove(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "CharacterController.Move";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 1, 2, Method); count.IsError())
				return Error(count.GetError());
			Result<glm::vec3> motion = GetVector(arguments, 0, Method, "motion");
			if (motion.IsError())
				return Error(motion.GetError());
			CollisionFlags flags = CollisionFlags::None;
			if (IsGiven(arguments, 1))
			{
				Result<double> deltaTime = arguments[1].ToFloat();
				if (deltaTime.IsError() || !std::isfinite(*deltaTime) || *deltaTime <= 0.0)
					return Error("{}: deltaTime must be a positive number", Method);
				flags = (*physics)->MoveCharacter(Entity(entity, &scene), *motion, static_cast<float>(*deltaTime));
			}
			else
				flags = (*physics)->MoveCharacter(Entity(entity, &scene), *motion);
			return Value::Int(static_cast<int64_t>(flags));
		}

		Result<Value> InvokeIsGrounded(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "CharacterController.IsGrounded";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			return Value::Bool((*physics)->IsCharacterGrounded(Entity(entity, &scene)));
		}

		Result<Value> InvokeCharacterVelocity(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "CharacterController.GetVelocity";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			return Value::Vec3((*physics)->GetCharacterVelocity(Entity(entity, &scene)));
		}

		Result<Value> InvokeCharacterGroundVelocity(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "CharacterController.GetGroundVelocity";
			Result<PhysicsScene*> physics = RequirePhysics(scene, entity, Method);
			if (physics.IsError())
				return Error(physics.GetError());
			if (Result<void> count = CheckArgumentCount(arguments, 0, 0, Method); count.IsError())
				return Error(count.GetError());
			return Value::Vec3((*physics)->GetCharacterGroundVelocity(Entity(entity, &scene)));
		}

		void AddMethod(entt::id_type component, std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType, decltype(MethodInfo::Invoke) invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			const bool added = ComponentRegistry::AddMethod(component, std::move(method));
			MP_CORE_ASSERT(added, "RegisterPhysicsMethods: the physics components are not registered");
		}

	}

	void RegisterPhysicsMethods()
	{
		const entt::id_type rigidbody = entt::type_hash<RigidbodyComponent>::value();
		AddMethod(rigidbody, "AddForce", "Adds a force (mode: Force, Acceleration, Impulse or VelocityChange; default Force).", { { "force", ValueType::Vec3 }, { "mode", ValueType::String } }, ValueType::None, InvokeAddForce);
		AddMethod(rigidbody, "AddForceAtPosition", "Adds a force at a world position, which also adds torque.", { { "force", ValueType::Vec3 }, { "position", ValueType::Vec3 }, { "mode", ValueType::String } }, ValueType::None, InvokeAddForceAtPosition);
		AddMethod(rigidbody, "AddTorque", "Adds a torque (mode: Force, Acceleration, Impulse or VelocityChange; default Force).", { { "torque", ValueType::Vec3 }, { "mode", ValueType::String } }, ValueType::None, InvokeAddTorque);
		AddMethod(rigidbody, "GetVelocity", "The linear velocity of the center of mass (m/s).", {}, ValueType::Vec3, InvokeGetVelocity);
		AddMethod(rigidbody, "SetVelocity", "Sets the linear velocity (dynamic bodies only).", { { "velocity", ValueType::Vec3 } }, ValueType::None, InvokeSetVelocity);
		AddMethod(rigidbody, "GetAngularVelocity", "The angular velocity (rad/s).", {}, ValueType::Vec3, InvokeGetAngularVelocity);
		AddMethod(rigidbody, "SetAngularVelocity", "Sets the angular velocity (dynamic bodies only).", { { "velocity", ValueType::Vec3 } }, ValueType::None, InvokeSetAngularVelocity);
		AddMethod(rigidbody, "MovePosition", "Moves the body to a world position at the next physics step.", { { "position", ValueType::Vec3 } }, ValueType::None, InvokeMovePosition);
		AddMethod(rigidbody, "MoveRotation", "Rotates the body to a world rotation at the next physics step.", { { "rotation", ValueType::Quat } }, ValueType::None, InvokeMoveRotation);
		AddMethod(rigidbody, "Sleep", "Puts the body to sleep until something wakes it.", {}, ValueType::None, InvokeSleep);
		AddMethod(rigidbody, "WakeUp", "Wakes the body up.", {}, ValueType::None, InvokeWakeUp);
		AddMethod(rigidbody, "IsSleeping", "Whether the body is asleep.", {}, ValueType::Bool, InvokeIsSleeping);

		const entt::id_type character = entt::type_hash<CharacterControllerComponent>::value();
		AddMethod(character, "Move", "Moves the character now, sliding along walls and climbing steps, and along with moving ground (rideMovingGround); returns collision flags (Sides 1, Above 2, Below 4).", { { "motion", ValueType::Vec3 }, { "deltaTime", ValueType::Float } }, ValueType::Int, InvokeMove);
		AddMethod(character, "IsGrounded", "Whether the last Move ended on walkable ground.", {}, ValueType::Bool, InvokeIsGrounded);
		AddMethod(character, "GetVelocity", "The velocity of the last Move (m/s), relative to the ground the character rides.", {}, ValueType::Vec3, InvokeCharacterVelocity);
		AddMethod(character, "GetGroundVelocity", "The velocity of the moving ground the last Move ended on (m/s), zero in the air. A jump keeps it when the script adds it to the moves until landing.", {}, ValueType::Vec3, InvokeCharacterGroundVelocity);
	}

}
