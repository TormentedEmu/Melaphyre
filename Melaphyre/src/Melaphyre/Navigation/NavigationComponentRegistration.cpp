#include "mppch.h"
#include "Melaphyre/Navigation/NavigationComponents.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <span>

// The navigation components' reflection and the NavMeshAgent methods (Docs/Design/Navigation.md §5).
// Registered from RegisterAllComponents(); the methods use the running scene's NavigationSystem.

namespace Melaphyre {

	namespace {

		constexpr double Large = 1000000.0;

		using Arguments = std::span<const Value>;

		Result<NavigationSystem*> PrepareAgentCall(Scene& scene, entt::entity entity, Arguments arguments, size_t count, std::string_view method)
		{
			NavigationSystem* navigation = NavigationSystem::Get(scene);
			if (navigation == nullptr)
				return Error("NavMeshAgent.{} requires a running scene", method);
			size_t given = arguments.size();
			while (given > 0 && arguments[given - 1].GetType() == ValueType::None)
				given--;
			if (given != count)
				return Error("NavMeshAgent.{} takes {} argument(s), got {}", method, count, given);
			if (!scene.IsValid(Entity(entity, &scene)))
				return Error("NavMeshAgent.{}: the entity is not valid", method);
			return navigation;
		}

		Result<glm::vec3> GetPosition(Arguments arguments, std::string_view method, std::string_view name)
		{
			Result<glm::vec3> vector = arguments[0].ToVec3();
			if (vector.IsError())
				return Error("NavMeshAgent.{}: {}: {}", method, name, vector.GetError());
			if (!Math::IsFinite(*vector))
				return Error("NavMeshAgent.{}: {} is not finite", method, name);
			return vector;
		}

		Result<Value> InvokeSetDestination(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<NavigationSystem*> navigation = PrepareAgentCall(scene, entity, arguments, 1, "SetDestination");
			if (navigation.IsError())
				return Error(navigation.GetError());
			Result<glm::vec3> destination = GetPosition(arguments, "SetDestination", "destination");
			if (destination.IsError())
				return Error(destination.GetError());
			Result<bool> set = (*navigation)->SetDestination(Entity(entity, &scene), *destination);
			if (set.IsError())
				return Error(set.GetError());
			return Value::Bool(*set);
		}

		Result<Value> InvokeStop(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<NavigationSystem*> navigation = PrepareAgentCall(scene, entity, arguments, 0, "Stop");
			if (navigation.IsError())
				return Error(navigation.GetError());
			if (Result<void> stopped = (*navigation)->Stop(Entity(entity, &scene)); stopped.IsError())
				return Error(stopped.GetError());
			return Value();
		}

		Result<Value> InvokeWarp(Scene& scene, entt::entity entity, Arguments arguments)
		{
			Result<NavigationSystem*> navigation = PrepareAgentCall(scene, entity, arguments, 1, "Warp");
			if (navigation.IsError())
				return Error(navigation.GetError());
			Result<glm::vec3> position = GetPosition(arguments, "Warp", "position");
			if (position.IsError())
				return Error(position.GetError());
			Result<bool> warped = (*navigation)->Warp(Entity(entity, &scene), *position);
			if (warped.IsError())
				return Error(warped.GetError());
			return Value::Bool(*warped);
		}

		MethodInfo MakeMethod(std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType, decltype(MethodInfo::Invoke) invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			return method;
		}

	}

	void RegisterNavigationComponents()
	{
		{
			ComponentBuilder<NavMeshSurfaceComponent> builder("NavMeshSurface", "Navigation", "Bakes where agents can walk from the scene's static geometry (navigation.bake, or Bake in the Inspector).");
			builder.DisplayName("NavMesh Surface");
			builder.Field("NavMeshData", &NavMeshSurfaceComponent::NavMeshData).Asset(AssetType::NavMesh).Tooltip("The baked navmesh (a .navmesh next to the scene)");
			builder.Field("UseGeometry", &NavMeshSurfaceComponent::UseGeometry).Enum({ "PhysicsColliders", "RenderMeshes" }).Tooltip("Static colliders (triggers excluded) or static MeshRenderers");
			builder.Field("CollectChildrenOnly", &NavMeshSurfaceComponent::CollectChildrenOnly).Tooltip("Only this entity and its children, instead of the whole scene");
			builder.Field("IncludeLayers", &NavMeshSurfaceComponent::IncludeLayers).Tooltip("Bit mask of the layers to bake (-1 = all)");
			builder.Field("AgentRadius", &NavMeshSurfaceComponent::AgentRadius).Range(0.0, 50.0).Group("Agent").Tooltip("Walkable area keeps this distance from walls");
			builder.Field("AgentHeight", &NavMeshSurfaceComponent::AgentHeight).Range(0.01, 100.0).Group("Agent").Tooltip("Headroom agents need");
			builder.Field("MaxSlope", &NavMeshSurfaceComponent::MaxSlope).Range(0.0, 89.0).Group("Agent").Tooltip("Steepest walkable slope, degrees");
			builder.Field("StepHeight", &NavMeshSurfaceComponent::StepHeight).Range(0.0, 50.0).Group("Agent").Tooltip("Highest step agents climb");
			builder.Field("VoxelSize", &NavMeshSurfaceComponent::VoxelSize).Range(0.0, 10.0).Group("Advanced").Tooltip("0 = AgentRadius / 3; smaller follows walls closely and bakes slower");
			builder.Field("MinRegionArea", &NavMeshSurfaceComponent::MinRegionArea).Range(0.0, 10000.0).Group("Advanced").Tooltip("Islands smaller than this (square metres) are dropped");
			builder.Register();
		}
		{
			ComponentBuilder<NavMeshAgentComponent> builder("NavMeshAgent", "Navigation", "Walks its entity along paths on the scene's navmesh, steering around other agents.");
			builder.DisplayName("NavMesh Agent");
			builder.Field("Speed", &NavMeshAgentComponent::Speed).Range(0.0, Large).Group("Steering").Tooltip("Maximum speed, metres per second");
			builder.Field("Acceleration", &NavMeshAgentComponent::Acceleration).Range(0.0, Large).Group("Steering").Tooltip("Metres per second squared");
			builder.Field("AngularSpeed", &NavMeshAgentComponent::AngularSpeed).Range(0.0, Large).Group("Steering").Tooltip("Degrees per second the entity turns towards its movement");
			builder.Field("StoppingDistance", &NavMeshAgentComponent::StoppingDistance).Range(0.0, Large).Group("Steering").Tooltip("Stops this far from the destination");
			builder.Field("Radius", &NavMeshAgentComponent::Radius).Range(0.05, 50.0).Group("Avoidance").Tooltip("For avoiding other agents");
			builder.Field("Height", &NavMeshAgentComponent::Height).Range(0.1, 100.0).Group("Avoidance");
			builder.Field("ObstacleAvoidance", &NavMeshAgentComponent::ObstacleAvoidance).Group("Avoidance").Tooltip("Steer around other agents");
			builder.Field("AvoidanceQuality", &NavMeshAgentComponent::AvoidanceQuality).Range(0.0, 3.0).Group("Avoidance").Tooltip("0 (cheapest) to 3 (best)");
			builder.Field("BaseOffset", &NavMeshAgentComponent::BaseOffset).Range(-Large, Large).Tooltip("The entity's height above the navmesh");
			builder.Field("UpdatePosition", &NavMeshAgentComponent::UpdatePosition).Tooltip("Off: the agent plans and steers, scripts move the entity (a CharacterController with the agent's velocity)");
			builder.Field("UpdateRotation", &NavMeshAgentComponent::UpdateRotation).Tooltip("Turn the entity towards its movement");
			builder.Field("IsStopped", &NavMeshAgentComponent::IsStopped).RuntimeOnly().Tooltip("Pauses the agent without dropping its path");
			builder.Field("HasPath", &NavMeshAgentComponent::HasPath).RuntimeOnly().ReadOnly().Tooltip("A destination was set and not reached yet");
			builder.Field("RemainingDistance", &NavMeshAgentComponent::RemainingDistance).RuntimeOnly().ReadOnly().Tooltip("Along the path to the destination (infinite without one)");
			builder.Field("Velocity", &NavMeshAgentComponent::Velocity).RuntimeOnly().ReadOnly().Tooltip("Metres per second");
			builder.Field("Destination", &NavMeshAgentComponent::Destination).RuntimeOnly().ReadOnly().Tooltip("The navmesh point the agent walks to");
			ComponentInfo& info = builder.Register();
			info.Methods.push_back(MakeMethod("SetDestination", "Walks to the navmesh point nearest the destination; false when it is off the navmesh.", { { "destination", ValueType::Vec3 } }, ValueType::Bool, InvokeSetDestination));
			info.Methods.push_back(MakeMethod("Stop", "Drops the path and halts (set isStopped to pause and keep it).", {}, ValueType::None, InvokeStop));
			info.Methods.push_back(MakeMethod("Warp", "Moves the agent to the navmesh point nearest the position without walking; false when it is off the navmesh.", { { "position", ValueType::Vec3 } }, ValueType::Bool, InvokeWarp));
		}
	}

}
