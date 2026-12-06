#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Animation/AnimationSystem.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

// The Animator component's reflection and methods for scripting, C# and remote control
// (Docs/Design/Animation.md §2.2, §10.1). Registered from RegisterAllComponents().

namespace Melaphyre {

	namespace {

		struct AnimatorCall
		{
			AnimationSystem* System = nullptr;
			Entity Animator;
		};

		// Checks the argument count and the entity. `needsSystem`: the scene must be playing.
		Result<AnimatorCall> PrepareCall(Scene& scene, entt::entity handle, std::span<const Value> arguments, size_t minArguments, size_t maxArguments, std::string_view method, bool needsSystem = true)
		{
			if (arguments.size() < minArguments || arguments.size() > maxArguments)
			{
				if (minArguments == maxArguments)
					return Error("Animator.{}: expected {} argument(s), got {}", method, minArguments, arguments.size());
				return Error("Animator.{}: expected {} to {} arguments, got {}", method, minArguments, maxArguments, arguments.size());
			}
			Entity entity(handle, &scene);
			if (!scene.IsValid(entity))
				return Error("Animator.{}: the entity does not exist", method);
			if (!entity.HasComponent<AnimatorComponent>())
				return Error("Animator.{}: '{}' has no Animator component", method, entity.GetName());
			AnimationSystem* system = scene.GetSystem<AnimationSystem>();
			if (needsSystem && !system)
				return Error("Animator.{}: scene '{}' is not playing", method, scene.GetName());
			return AnimatorCall{ system, entity };
		}

		// Lua and C# pass omitted trailing arguments as None.
		bool IsGiven(std::span<const Value> arguments, size_t index)
		{
			return index < arguments.size() && arguments[index].GetType() != ValueType::None;
		}

		Result<std::string> ReadName(const Value& value, std::string_view method, std::string_view parameter)
		{
			if (value.GetType() != ValueType::String)
				return Error("Animator.{}: {} must be a string", method, parameter);
			return value.GetString();
		}

		Result<float> ReadFloat(const Value& value, std::string_view method, std::string_view parameter)
		{
			Result<double> number = value.ToFloat();
			if (number.IsError())
				return Error("Animator.{}: {}: {}", method, parameter, number.GetError());
			if (!std::isfinite(*number) || std::abs(*number) > static_cast<double>(std::numeric_limits<float>::max()))
				return Error("Animator.{}: {} is not a finite number", method, parameter);
			return static_cast<float>(*number);
		}

		Result<float> ReadOptionalFloat(std::span<const Value> arguments, size_t index, float fallback, std::string_view method, std::string_view parameter)
		{
			if (!IsGiven(arguments, index))
				return fallback;
			return ReadFloat(arguments[index], method, parameter);
		}

		Result<Value> InvokePlay(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 2, "Play");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> state = ReadName(arguments[0], "Play", "State");
			if (state.IsError())
				return Error(state.GetError());
			Result<float> time = ReadOptionalFloat(arguments, 1, 0.0f, "Play", "NormalizedTime");
			if (time.IsError())
				return Error(time.GetError());
			if (Result<void> played = call->System->Play(call->Animator, *state, *time); played.IsError())
				return Error(played.GetError());
			return Value();
		}

		Result<Value> InvokeCrossFade(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 2, 3, "CrossFade");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> state = ReadName(arguments[0], "CrossFade", "State");
			if (state.IsError())
				return Error(state.GetError());
			Result<float> duration = ReadFloat(arguments[1], "CrossFade", "Duration");
			if (duration.IsError())
				return Error(duration.GetError());
			Result<float> time = ReadOptionalFloat(arguments, 2, 0.0f, "CrossFade", "NormalizedTime");
			if (time.IsError())
				return Error(time.GetError());
			if (Result<void> faded = call->System->CrossFade(call->Animator, *state, *duration, *time); faded.IsError())
				return Error(faded.GetError());
			return Value();
		}

		Result<Value> InvokeSetFloat(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 2, 2, "SetFloat");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "SetFloat", "Name");
			if (name.IsError())
				return Error(name.GetError());
			Result<double> value = arguments[1].ToFloat();
			if (value.IsError())
				return Error("Animator.SetFloat: Value: {}", value.GetError());
			if (Result<void> set = call->System->SetFloat(call->Animator, *name, *value); set.IsError())
				return Error(set.GetError());
			return Value();
		}

		Result<Value> InvokeGetFloat(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 1, "GetFloat");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "GetFloat", "Name");
			if (name.IsError())
				return Error(name.GetError());
			Result<double> value = call->System->GetFloat(call->Animator, *name);
			if (value.IsError())
				return Error(value.GetError());
			return Value::Float(*value);
		}

		Result<Value> InvokeSetInteger(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 2, 2, "SetInteger");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "SetInteger", "Name");
			if (name.IsError())
				return Error(name.GetError());
			Result<int64_t> value = arguments[1].ToInt();
			if (value.IsError())
				return Error("Animator.SetInteger: Value: {}", value.GetError());
			if (Result<void> set = call->System->SetInteger(call->Animator, *name, *value); set.IsError())
				return Error(set.GetError());
			return Value();
		}

		Result<Value> InvokeGetInteger(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 1, "GetInteger");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "GetInteger", "Name");
			if (name.IsError())
				return Error(name.GetError());
			Result<int64_t> value = call->System->GetInteger(call->Animator, *name);
			if (value.IsError())
				return Error(value.GetError());
			return Value::Int(*value);
		}

		Result<Value> InvokeSetBool(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 2, 2, "SetBool");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "SetBool", "Name");
			if (name.IsError())
				return Error(name.GetError());
			Result<bool> value = arguments[1].ToBool();
			if (value.IsError())
				return Error("Animator.SetBool: Value: {}", value.GetError());
			if (Result<void> set = call->System->SetBool(call->Animator, *name, *value); set.IsError())
				return Error(set.GetError());
			return Value();
		}

		Result<Value> InvokeGetBool(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 1, "GetBool");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "GetBool", "Name");
			if (name.IsError())
				return Error(name.GetError());
			Result<bool> value = call->System->GetBool(call->Animator, *name);
			if (value.IsError())
				return Error(value.GetError());
			return Value::Bool(*value);
		}

		Result<Value> InvokeSetTrigger(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 1, "SetTrigger");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "SetTrigger", "Name");
			if (name.IsError())
				return Error(name.GetError());
			if (Result<void> set = call->System->SetTrigger(call->Animator, *name); set.IsError())
				return Error(set.GetError());
			return Value();
		}

		Result<Value> InvokeResetTrigger(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 1, "ResetTrigger");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "ResetTrigger", "Name");
			if (name.IsError())
				return Error(name.GetError());
			if (Result<void> reset = call->System->ResetTrigger(call->Animator, *name); reset.IsError())
				return Error(reset.GetError());
			return Value();
		}

		Result<Value> InvokeGetCurrentState(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 0, 0, "GetCurrentState");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> state = call->System->GetCurrentState(call->Animator);
			if (state.IsError())
				return Error(state.GetError());
			return Value::String(std::move(*state));
		}

		Result<Value> InvokeGetNextState(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 0, 0, "GetNextState");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> state = call->System->GetNextState(call->Animator);
			if (state.IsError())
				return Error(state.GetError());
			return Value::String(std::move(*state));
		}

		Result<Value> InvokeIsInTransition(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 0, 0, "IsInTransition");
			if (call.IsError())
				return Error(call.GetError());
			Result<bool> transition = call->System->IsInTransition(call->Animator);
			if (transition.IsError())
				return Error(transition.GetError());
			return Value::Bool(*transition);
		}

		Result<Value> InvokeGetNormalizedTime(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 0, 0, "GetNormalizedTime");
			if (call.IsError())
				return Error(call.GetError());
			Result<double> time = call->System->GetNormalizedTime(call->Animator);
			if (time.IsError())
				return Error(time.GetError());
			return Value::Float(*time);
		}

		Result<Value> InvokeHasState(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 1, "HasState");
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "HasState", "State");
			if (name.IsError())
				return Error(name.GetError());
			Result<bool> has = call->System->HasState(call->Animator, *name);
			if (has.IsError())
				return Error(has.GetError());
			return Value::Bool(*has);
		}

		Result<Value> InvokeGetBone(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 1, 1, "GetBone", false);
			if (call.IsError())
				return Error(call.GetError());
			Result<std::string> name = ReadName(arguments[0], "GetBone", "Name");
			if (name.IsError())
				return Error(name.GetError());
			const Entity bone = AnimationSystem::FindBone(call->Animator, *name);
			return bone ? Value::Entity(bone.GetUUID()) : Value();
		}

		Result<Value> InvokeAttach(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 2, 2, "Attach");
			if (call.IsError())
				return Error(call.GetError());
			if (arguments[0].GetType() != ValueType::Entity)
				return Error("Animator.Attach: Entity must be an entity");
			const Entity attached = scene.GetEntityByUUID(arguments[0].GetEntity());
			if (!attached || scene.IsPendingDestroy(attached))
				return Error("Animator.Attach: the entity to attach does not exist");
			Result<std::string> name = ReadName(arguments[1], "Attach", "Bone");
			if (name.IsError())
				return Error(name.GetError());
			const Entity bone = AnimationSystem::FindBone(call->Animator, *name);
			if (!bone)
				return Error("Animator.Attach: '{}' has no bone named '{}'", call->Animator.GetName(), *name);
			// The local transform stays: it is the offset from the bone (a weapon's grip).
			if (Result<void> parented = scene.SetParent(attached, bone, false); parented.IsError())
				return Error("Animator.Attach: {}", parented.GetError());
			return Value();
		}

		Result<Value> InvokeGetDeltaPosition(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 0, 0, "GetDeltaPosition");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Vec3(call->System->GetDeltaPosition(call->Animator));
		}

		Result<Value> InvokeGetDeltaRotation(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AnimatorCall> call = PrepareCall(scene, entity, arguments, 0, 0, "GetDeltaRotation");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Quat(call->System->GetDeltaRotation(call->Animator));
		}

		MethodInfo MakeMethod(std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType,
			std::function<Result<Value>(Scene&, entt::entity, std::span<const Value>)> invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			return method;
		}

		void AddAnimatorMethods(ComponentInfo& info)
		{
			info.Methods.push_back(MakeMethod("Play", "Switches to a state at once, at NormalizedTime (default 0).", { { "State", ValueType::String }, { "NormalizedTime", ValueType::Float } }, ValueType::None, InvokePlay));
			info.Methods.push_back(MakeMethod("CrossFade", "Blends to a state over Duration seconds, starting it at NormalizedTime (default 0).",
				{ { "State", ValueType::String }, { "Duration", ValueType::Float }, { "NormalizedTime", ValueType::Float } }, ValueType::None, InvokeCrossFade));
			info.Methods.push_back(MakeMethod("SetFloat", "Sets a Float parameter.", { { "Name", ValueType::String }, { "Value", ValueType::Float } }, ValueType::None, InvokeSetFloat));
			info.Methods.push_back(MakeMethod("GetFloat", "The value of a Float parameter.", { { "Name", ValueType::String } }, ValueType::Float, InvokeGetFloat));
			info.Methods.push_back(MakeMethod("SetInteger", "Sets an Int parameter.", { { "Name", ValueType::String }, { "Value", ValueType::Int } }, ValueType::None, InvokeSetInteger));
			info.Methods.push_back(MakeMethod("GetInteger", "The value of an Int parameter.", { { "Name", ValueType::String } }, ValueType::Int, InvokeGetInteger));
			info.Methods.push_back(MakeMethod("SetBool", "Sets a Bool parameter.", { { "Name", ValueType::String }, { "Value", ValueType::Bool } }, ValueType::None, InvokeSetBool));
			info.Methods.push_back(MakeMethod("GetBool", "The value of a Bool parameter.", { { "Name", ValueType::String } }, ValueType::Bool, InvokeGetBool));
			info.Methods.push_back(MakeMethod("SetTrigger", "Sets a Trigger parameter; the next transition that tests it consumes it.", { { "Name", ValueType::String } }, ValueType::None, InvokeSetTrigger));
			info.Methods.push_back(MakeMethod("ResetTrigger", "Clears a Trigger parameter that no transition consumed.", { { "Name", ValueType::String } }, ValueType::None, InvokeResetTrigger));
			info.Methods.push_back(MakeMethod("GetCurrentState", "The name of the current state (a crossfade's source).", {}, ValueType::String, InvokeGetCurrentState));
			info.Methods.push_back(MakeMethod("GetNextState", "The name of a running crossfade's destination, or \"\".", {}, ValueType::String, InvokeGetNextState));
			info.Methods.push_back(MakeMethod("IsInTransition", "Whether a crossfade is running.", {}, ValueType::Bool, InvokeIsInTransition));
			info.Methods.push_back(MakeMethod("GetNormalizedTime", "The current state's time in clip lengths (1.5 = halfway through the second loop).", {}, ValueType::Float, InvokeGetNormalizedTime));
			info.Methods.push_back(MakeMethod("HasState", "Whether the controller has a state of that name.", { { "State", ValueType::String } }, ValueType::Bool, InvokeHasState));
			info.Methods.push_back(MakeMethod("GetBone", "The first entity named Name below the Animator (a bone), or nil.", { { "Name", ValueType::String } }, ValueType::Entity, InvokeGetBone));
			info.Methods.push_back(MakeMethod("Attach", "Parents Entity to the bone named Bone, keeping its local transform as the offset (a sword in a hand).",
				{ { "Entity", ValueType::Entity }, { "Bone", ValueType::String } }, ValueType::None, InvokeAttach));
			info.Methods.push_back(MakeMethod("GetDeltaPosition", "The root motion of the last update in world space (zero with RootMotion Off).", {}, ValueType::Vec3, InvokeGetDeltaPosition));
			info.Methods.push_back(MakeMethod("GetDeltaRotation", "The root rotation of the last update about the entity's up axis (identity with RootMotion Off).", {}, ValueType::Quat, InvokeGetDeltaRotation));
		}

	}

	void RegisterAnimationComponents()
	{
		ComponentBuilder<AnimatorComponent> builder("Animator", "Animation", "Plays an animator controller (states, parameters and crossfades) on the entity's bones.");
		builder.Field("Controller", &AnimatorComponent::Controller).Asset(AssetType::AnimatorController);
		builder.Field("Speed", &AnimatorComponent::Speed).Range(0.0, 100.0).Tooltip("Multiplies the speed of every state");
		builder.Field("RootMotion", &AnimatorComponent::RootMotion).Enum({ "Off", "Apply", "Manual" }).Tooltip("Off: the root bone keeps its motion. Apply: the motion moves the entity (or its CharacterController). Manual: scripts read it with GetDeltaPosition/GetDeltaRotation");
		builder.Field("UpdateMode", &AnimatorComponent::UpdateMode).Enum({ "Normal", "UnscaledTime" }).Tooltip("UnscaledTime keeps animating while the time scale is 0");
		ComponentInfo& info = builder.Register();
		AddAnimatorMethods(info);
	}

}
