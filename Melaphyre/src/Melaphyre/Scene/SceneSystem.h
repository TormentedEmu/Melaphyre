#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Timestep.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class Entity;
	class Scene;
	struct ComponentInfo;

	// A subsystem that runs while a scene plays (physics, audio, scripting, plugins). Systems are
	// created by the SceneSystemRegistry when the scene starts and destroyed when it stops, so
	// Scene.cpp never changes when a subsystem is added (Docs/Architecture.md §4.5).
	//
	// Per frame, in order: OnBeginFrame, OnBeforeFixedUpdate and OnFixedUpdate (zero or more times),
	// OnAfterFixedUpdates, OnUpdate, OnLateUpdate, then the final transform update and OnPostUpdate.
	// Systems run in ascending Order within each step; OnRuntimeStop runs in descending Order.
	class ISceneSystem
	{
	public:
		virtual ~ISceneSystem() = default;

		virtual void OnRuntimeStart() {}
		virtual void OnRuntimeStop() {}
		virtual void OnBeginFrame([[maybe_unused]] Timestep timestep) {}
		// Before any system's OnFixedUpdate of the same step.
		virtual void OnBeforeFixedUpdate([[maybe_unused]] Timestep fixedTimestep) {}
		virtual void OnFixedUpdate([[maybe_unused]] Timestep fixedTimestep) {}
		// Once every frame, after its fixed steps (also when it had none).
		virtual void OnAfterFixedUpdates() {}
		virtual void OnUpdate([[maybe_unused]] Timestep timestep) {}
		virtual void OnLateUpdate([[maybe_unused]] Timestep timestep) {}
		virtual void OnPostUpdate([[maybe_unused]] Timestep timestep) {}
		virtual void OnPauseChanged([[maybe_unused]] bool paused) {}

		// Called after an entity is created (including copies made by Duplicate and Instantiate,
		// which then report each of their non-required components through OnComponentAdded).
		virtual void OnEntityCreated(Entity entity);
		// Called before the entity (and each of its descendants, children first) is destroyed.
		virtual void OnEntityDestroyed(Entity entity);
		virtual void OnComponentAdded(Entity entity, const ComponentInfo& component);
		// Called before the component is removed.
		virtual void OnComponentRemoved(Entity entity, const ComponentInfo& component);
		// Called after fields of the component were changed through Scene::SetComponentField (scripts,
		// the editor, remote control) or Scene::NotifyComponentChanged. Code that writes component
		// structs directly does not notify, so systems that must see every change still compare.
		virtual void OnComponentChanged(Entity entity, const ComponentInfo& component);
		// Called when the entity may have become active or inactive in the hierarchy (its own flag, an
		// ancestor's, or a new parent), once per affected entity, parents first; read the new state
		// with Entity::IsActiveInHierarchy(). Scene::SetEntityActive, SetComponentField and SetParent
		// report at once; direct writes of EntityInfoComponent::Active are found by the scene's next
		// UpdateWorldTransforms() (every frame starts with one), so no change is ever missed.
		virtual void OnEntityActiveChanged(Entity entity);
		// Called after Scene::SetParent moved the entity (with its subtree) under another parent.
		virtual void OnEntityParentChanged(Entity entity);
	};

	struct SceneSystemDescriptor
	{
		std::string Name;
		int32_t Order = 0;              // lower runs first
		bool RunsInSimulation = false;  // also created in Simulate mode (physics without scripts)
		std::function<Scope<ISceneSystem>(Scene& scene)> Create;
	};

	// Factories of the scene systems, registered once at startup by each module.
	class SceneSystemRegistry
	{
	public:
		static void Register(SceneSystemDescriptor descriptor);
		static void Unregister(std::string_view name);
		static void Clear();
		static const std::vector<SceneSystemDescriptor>& GetAll();
	};

}
