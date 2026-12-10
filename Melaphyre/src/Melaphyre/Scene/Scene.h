#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Debug/ProfileTypes.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class Entity;
	class Prefab;
	class Value;
	struct ComponentInfo;
	struct FieldInfo;

	// A world of entities (Docs/Architecture.md §4.5): an EnTT registry with Unity-style hierarchy,
	// active state and play-mode lifecycle. Entities are created with ID, EntityInfo, Relationship,
	// Transform and WorldTransform components.
	//
	// While the scene runs, DestroyEntity() is deferred to the end of the frame so systems and
	// scripts never see entities vanish mid-update; in edit mode it is immediate.
	class Scene
	{
	public:
		explicit Scene(std::string name = "Untitled");
		~Scene();

		Scene(const Scene&) = delete;
		Scene& operator=(const Scene&) = delete;

		// Deep copy with the same UUIDs (Play mode runs on a copy of the edited scene).
		static Ref<Scene> Copy(const Scene& source);

		// --- Entities ---------------------------------------------------------------------------
		Entity CreateEntity(const std::string& name = "Entity");
		Entity CreateEntity(const std::string& name, Entity parent);
		// Fails (returns an invalid entity) when the UUID is 0 or already used.
		Entity CreateEntityWithUUID(UUID uuid, const std::string& name = "Entity");
		Entity CreateEntityWithUUID(UUID uuid, const std::string& name, Entity parent);
		// Destroys the entity and its descendants.
		void DestroyEntity(Entity entity);
		// Copies the entity and its descendants (fresh UUIDs, internal references remapped) and
		// places the copy right after the original among its siblings.
		Entity DuplicateEntity(Entity entity);
		// Copies the prefab's root and descendants into this scene (fresh UUIDs, remapped references)
		// and records the prefab link on every created entity, except those of prefabs inside it, which
		// keep the link to their own.
		Entity Instantiate(const Prefab& prefab, std::optional<glm::vec3> position = std::nullopt, std::optional<glm::quat> rotation = std::nullopt);
		Entity Instantiate(const Prefab& prefab, std::optional<glm::vec3> position, std::optional<glm::quat> rotation, Entity parent);
		// Copies an entity and its descendants from another scene (fresh UUIDs, remapped references).
		Entity CopyEntityFrom(const Scene& source, Entity sourceRoot);
		Entity CopyEntityFrom(const Scene& source, Entity sourceRoot, Entity parent);
		// The same with chosen UUIDs for the entities `ids` knows; it maps every copied entity afterwards.
		Entity CopyEntityFrom(const Scene& source, Entity sourceRoot, Entity parent, std::unordered_map<UUID, UUID>& ids);
		// Replaces every entity reference in `value` that `mapping` knows (nested arrays and maps included,
		// for example script properties); whether there was one.
		static bool RemapEntityReferences(Value& value, const std::unordered_map<UUID, UUID>& mapping);

		bool IsValid(Entity entity) const;
		bool IsPendingDestroy(Entity entity) const;
		Entity GetEntityByUUID(UUID uuid) const;
		Entity FindEntityByName(std::string_view name) const;
		std::vector<Entity> FindEntitiesWithTag(std::string_view tag) const;
		// The active primary camera with the highest Depth (first in hierarchy order on ties).
		Entity GetPrimaryCameraEntity() const;
		size_t GetEntityCount() const { return m_EntityMap.size(); }

		// --- Hierarchy --------------------------------------------------------------------------
		// One entity of the hierarchy order and the position of its parent's node in that order.
		struct HierarchyNode
		{
			static constexpr uint32_t NoParent = 0xFFFFFFFFu;

			entt::entity Handle = entt::null;
			UUID ID = 0;
			uint32_t Parent = NoParent; // a root's
			uint32_t ChildCount = 0;    // when the order was built (it is checked against the live hierarchy)
		};

		const std::vector<UUID>& GetRootEntities() const { return m_RootEntities; }
		// Every entity reachable from the roots, parents before children, siblings in order, with the
		// position of each parent: the per-frame walks (world transforms, rendering) iterate it instead of
		// looking every child up by its ID. Each call compares it with the live hierarchy (one linear pass,
		// no lookups) and rebuilds it when anything moved; the span is valid until the next call.
		std::span<const HierarchyNode> GetHierarchyOrder();
		// --- Change tracking for caches over entities (the renderer's LOD groups) ------------------
		// Unique per Scene object in the process, so a cache never mistakes one scene's entities for another's.
		uint64_t GetInstanceID() const { return m_InstanceID; }
		// Change when a LODGroup is added, replaced or removed, and when an existing entity changes parent.
		uint64_t GetLODGroupVersion() const { return m_LODGroupVersion; }
		uint64_t GetParentVersion() const { return m_ParentVersion; }
		// Entity creations and destructions in order, numbered from 0: a cache reads the ones since the number
		// it saw last. The log keeps the last StructureLogCapacity; a cache further behind rebuilds.
		struct StructureChange
		{
			entt::entity Handle = entt::null;
			UUID ID = 0;
			bool Created = false;
		};
		static constexpr uint64_t StructureLogCapacity = 1024;
		uint64_t GetStructureSequence() const { return m_StructureSequence; }
		// The change numbered `sequence`, or nullptr when the log no longer (or not yet) holds it.
		const StructureChange* GetStructureChange(uint64_t sequence) const;
		// Every entity, parents before children, siblings in order.
		std::vector<Entity> GetEntitiesInHierarchyOrder() const;
		// Where an entity sits in that order: its sibling indices from the root down. Positions compare
		// lexicographically (std::vector's operator<) in hierarchy order.
		std::vector<size_t> GetHierarchyPosition(Entity entity) const;
		// Moves `entity` under `parent` (an invalid parent makes it a root), as the last child. With
		// `keepWorldTransform` the local transform is recomputed so the entity does not move.
		Result<void> SetParent(Entity entity, Entity parent, bool keepWorldTransform = true);
		Result<void> SetSiblingIndex(Entity entity, size_t index);
		size_t GetSiblingIndex(Entity entity) const;
		bool IsDescendantOf(Entity entity, Entity ancestor) const;
		// The entity and all its ancestors are active.
		bool IsActiveInHierarchy(Entity entity) const;
		// Sets the entity's own active flag (activeSelf) and tells the running systems at once:
		// OnComponentChanged for EntityInfo and OnEntityActiveChanged for each entity of the subtree
		// whose active-in-hierarchy state changed. (Writing EntityInfoComponent::Active directly is seen
		// by the systems at the next UpdateWorldTransforms().)
		void SetEntityActive(Entity entity, bool active);

		// --- Transforms -------------------------------------------------------------------------
		// Brings every cached WorldTransformComponent up to date with the local transforms (entities whose
		// local transform, parent and parent matrix are unchanged keep their matrix; code that writes a matrix
		// itself calls WorldTransformComponent::Invalidate), and reports active-in-hierarchy changes nobody
		// announced (direct writes of EntityInfoComponent::Active) to the running systems
		// (ISceneSystem::OnEntityActiveChanged).
		void UpdateWorldTransforms();
		// The world matrix computed now from the local transforms (never stale).
		glm::mat4 GetWorldTransform(Entity entity) const;
		// Sets the local transform so the world transform becomes `world` (shear is discarded). Fails for
		// degenerate matrices (zero scale, collinear axes) and non-affine ones.
		Result<void> SetWorldTransform(Entity entity, const glm::mat4& world);

		// --- Components through reflection ------------------------------------------------------
		// Adds a default component (or returns the existing one) and notifies the running systems.
		void* AddComponent(Entity entity, const ComponentInfo& component);
		Result<void> RemoveComponent(Entity entity, const ComponentInfo& component);
		// Called by Entity::AddComponent/RemoveComponent; notifies the running systems.
		void NotifyComponentAdded(Entity entity, entt::id_type type);
		void NotifyComponentRemoved(Entity entity, entt::id_type type);
		// Sets a reflected field (FieldInfo::Set: conversion and range rules) and then notifies the
		// running systems (ISceneSystem::OnComponentChanged). The shared path for field edits made by
		// scripts, the editor and remote control. Fails when the entity or the component is missing or
		// the value does not convert; nothing is notified then.
		Result<void> SetComponentField(Entity entity, const ComponentInfo& component, const FieldInfo& field, const Value& value);
		// Tells the running systems that `component` of `entity` was changed in place.
		void NotifyComponentChanged(Entity entity, const ComponentInfo& component);

		// --- Runtime ----------------------------------------------------------------------------
		void OnRuntimeStart();
		void OnRuntimeStop();
		void OnUpdateRuntime(Timestep timestep);
		// Physics without scripts (the editor's Simulate mode).
		void OnSimulationStart();
		void OnSimulationStop();
		void OnUpdateSimulation(Timestep timestep);
		// Edit mode: keeps the cached world transforms current.
		void OnUpdateEditor(Timestep timestep);

		bool IsRunning() const { return m_IsRunning; }
		bool IsSimulating() const { return m_IsSimulating; }
		bool IsPaused() const { return m_IsPaused; }
		void SetPaused(bool paused);
		// While paused, advances the given number of frames, each by exactly one fixed timestep.
		void Step(uint32_t frames = 1);

		float GetFixedTimestep() const { return m_FixedTimestep; }
		void SetFixedTimestep(float seconds);
		void SetMaxFixedStepsPerFrame(uint32_t steps) { m_MaxFixedStepsPerFrame = std::max(1u, steps); }
		float GetTimeScale() const { return m_TimeScale; }
		void SetTimeScale(float scale);
		// True while the systems' OnFixedUpdate callbacks run (Unity's Time.inFixedTimeStep): code called
		// from there covers one fixed step, not the frame's deltaTime.
		bool IsInFixedUpdate() const { return m_InFixedUpdate; }
		// Fraction of a fixed step left in the accumulator, for render interpolation.
		float GetFixedStepAlpha() const { return m_FixedTimestep > 0.0f ? m_FixedAccumulator / m_FixedTimestep : 0.0f; }
		// Scaled time since OnRuntimeStart and the number of frames run.
		double GetTime() const { return m_Time; }
		uint64_t GetFrameCount() const { return m_FrameCount; }
		float GetLastDeltaTime() const { return m_LastDeltaTime; }
		// The same without the time scale: they keep advancing while the time scale is 0. A stepped
		// frame of a paused scene counts one fixed step.
		double GetUnscaledTime() const { return m_UnscaledTime; }
		float GetLastUnscaledDeltaTime() const { return m_LastUnscaledDeltaTime; }

		// Running systems.
		ISceneSystem* GetSystem(std::string_view name) const;
		template<typename T>
		T* GetSystem() const
		{
			for (const auto& entry : m_Systems)
			{
				if (T* system = dynamic_cast<T*>(entry.System.get()))
					return system;
			}
			return nullptr;
		}

		const std::string& GetName() const { return m_Name; }
		void SetName(std::string name) { m_Name = std::move(name); }

		entt::registry& GetRegistry() { return m_Registry; }
		const entt::registry& GetRegistry() const { return m_Registry; }

		template<typename... Components>
		auto GetAllEntitiesWith()
		{
			return m_Registry.view<Components...>();
		}
	private:
		// The profiler's scope of each per-frame phase of a system ("Physics.FixedUpdate").
		enum class SystemPhase : uint8_t
		{
			BeginFrame = 0,
			FixedUpdate,
			Update,
			LateUpdate,
			PostUpdate,
			Count
		};

		struct RunningSystem
		{
			std::string Name;
			int32_t Order = 0;
			Scope<ISceneSystem> System;
			std::array<ProfileScopeId, static_cast<size_t>(SystemPhase::Count)> ProfileScopes = {};
		};

		void StartSystems(bool simulation);
		void StopSystems();
		void Advance(Timestep timestep);
		void DestroyEntityImmediate(Entity entity);
		void ProcessPendingDestroys();
		void DetachFromParent(Entity entity);
		void AttachToParent(Entity entity, Entity parent, std::optional<size_t> index = std::nullopt);
		Entity CopySubtree(const Scene& source, Entity sourceRoot, Entity targetParent, std::optional<size_t> index, std::unordered_map<UUID, UUID>& mapping);
		void NotifySubtreeAdded(Entity root);
		// Brings the cached active-in-hierarchy states of `root`'s subtree up to date; with `notify` the
		// running systems hear about each change (OnEntityActiveChanged).
		void RefreshActiveStates(Entity root, bool notify);
		void NotifyActiveChanges(const std::vector<UUID>& changed);
		bool IsHierarchyOrderCurrent() const;
		void RebuildHierarchyOrder();
		void OnEntityCreated(entt::registry& registry, entt::entity entity);
		void OnEntityDestroyed(entt::registry& registry, entt::entity entity);
		void OnLODGroupChanged(entt::registry& registry, entt::entity entity);
		void RecordStructureChange(entt::entity entity, bool created);
		void ConnectStructureSignals();
		void DisconnectStructureSignals();
	private:
		std::string m_Name;
		entt::registry m_Registry;
		uint64_t m_InstanceID = 0;
		uint64_t m_LODGroupVersion = 0;
		uint64_t m_ParentVersion = 0;
		uint64_t m_StructureSequence = 0;
		std::vector<StructureChange> m_StructureLog; // a ring of StructureLogCapacity, allocated at the first change
		// A flat hash map: the hierarchy walks (world transforms, rendering) look up every entity by its ID
		// several times per frame, and its packed storage keeps those lookups in cache.
		entt::dense_map<UUID, entt::entity> m_EntityMap;
		std::vector<UUID> m_RootEntities;

		std::vector<RunningSystem> m_Systems;
		// The hierarchy order of GetHierarchyOrder(): the nodes, every node's children (in node order) and
		// the roots it was built from. Not reusable after a build that met a cycle or a dangling child.
		std::vector<HierarchyNode> m_HierarchyOrder;
		std::vector<UUID> m_HierarchyChildren;
		std::vector<UUID> m_HierarchyRoots;
		bool m_HierarchyOrderReusable = false;
		std::vector<std::pair<UUID, uint32_t>> m_HierarchyStack; // reused by the rebuild: an ID and its parent's node
		// UpdateWorldTransforms(): per node, its world matrix and whether it is active and was recomputed.
		struct TransformState
		{
			const glm::mat4* World = nullptr;
			bool Active = true;
			bool Changed = false;
		};
		std::vector<TransformState> m_TransformStates;
		std::vector<UUID> m_PendingDestroy;
		std::unordered_set<UUID> m_PendingDestroySet;

		bool m_IsRunning = false;
		bool m_IsSimulating = false;
		bool m_IsPaused = false;
		bool m_InFixedUpdate = false;
		uint32_t m_StepFrames = 0;
		float m_FixedTimestep = 1.0f / 60.0f;
		uint32_t m_MaxFixedStepsPerFrame = 8;
		float m_FixedAccumulator = 0.0f;
		float m_TimeScale = 1.0f;
		float m_LastDeltaTime = 0.0f;
		float m_LastUnscaledDeltaTime = 0.0f;
		double m_Time = 0.0;
		double m_UnscaledTime = 0.0;
		uint64_t m_FrameCount = 0;

		friend class Entity;
		friend class SceneDocumentReader;
	};

}
