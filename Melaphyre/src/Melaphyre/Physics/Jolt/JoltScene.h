#pragma once

// Private to Melaphyre/Physics: the implementation behind PhysicsScene. Main thread only; Jolt's worker
// threads only run inside JoltScene::Step (PhysicsSystem::Update) and touch the contact listener and
// the JoltBody records read-only.

#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Physics/Jolt/JoltBodyRecord.h"
#include "Melaphyre/Physics/Jolt/JoltContactListener.h"
#include "Melaphyre/Physics/Jolt/JoltJointRecord.h"
#include "Melaphyre/Physics/Jolt/JoltLayers.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Physics/PhysicsTypes.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/AllowedDOFs.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/MassProperties.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Melaphyre {

	class Scene;

	// Warnings that are reported once per entity.
	enum class PhysicsWarning : uint8_t
	{
		ColliderSkipped = 0,
		ColliderAdjusted,
		MeshCollider,
		NonConvexMesh,
		AllAxesFrozen,
		MassClamped,
		DampingClamped,
		LayerClamped,
		CharacterExtraComponents,
		CharacterInvalid,
		BodyLimit,
		NoBody,
		KinematicVelocity,
		NonFinitePose,
		JointWithoutRigidbody,
		JointConnectedMissing,
		JointConnectedSelf,
		JointConnectedNoBody,
		JointInvalid
	};

	// The physics state of an entity that has physics components, re-resolved when a scene notification
	// says its components, activation or ancestors may have changed (JoltScene::ProcessStructureChanges).
	struct TrackedEntity
	{
		UUID ID = 0;
		UUID Owner = 0; // the entity whose record holds this entity's colliders (or itself)
		uint8_t Components = 0;
		bool Active = false;
	};

	// One contact between two sub-shapes, as Jolt reports it.
	struct SubShapeKey
	{
		uint32_t Body1 = 0;
		uint32_t SubShape1 = 0;
		uint32_t Body2 = 0;
		uint32_t SubShape2 = 0;

		bool operator==(const SubShapeKey&) const = default;
	};

	struct SubShapeKeyHash
	{
		size_t operator()(const SubShapeKey& key) const;
	};

	// Events are per pair of collider entities and kind; A has the smaller UUID.
	struct PairKey
	{
		UUID A = 0;
		UUID B = 0;
		bool Trigger = false;

		bool operator==(const PairKey&) const = default;
	};

	struct PairKeyHash
	{
		size_t operator()(const PairKey& key) const;
	};

	struct PairState
	{
		int32_t Count = 0;          // sub-shape contacts between the two entities
		bool Dormant = false;       // both bodies fell asleep while touching (no Exit)
		bool PendingExit = false;   // contacts dropped by a shape rebuild; Exit unless found again
		bool Touched = false;       // reported (added or persisted) in the current step
		bool EnteredThisStep = false;
		bool TriggerA = false;      // side A is a trigger
		bool TriggerB = false;
		uint32_t BodyA = 0;         // BodyID (index and sequence) of each side
		uint32_t BodyB = 0;
		UUID BodyEntityA = 0;
		UUID BodyEntityB = 0;
		glm::vec3 Point = glm::vec3(0.0f);
		glm::vec3 Normal = glm::vec3(0.0f);           // from A towards B
		glm::vec3 RelativeVelocity = glm::vec3(0.0f); // B relative to A
	};

	struct QueuedContactEvent
	{
		PairKey Key;
		ContactPhase Phase = ContactPhase::Enter;
		bool TriggerA = false;
		bool TriggerB = false;
		UUID BodyEntityA = 0;
		UUID BodyEntityB = 0;
		glm::vec3 Point = glm::vec3(0.0f);
		glm::vec3 Normal = glm::vec3(0.0f);
		glm::vec3 RelativeVelocity = glm::vec3(0.0f);
		glm::vec3 Impulse = glm::vec3(0.0f);
	};

	enum class SlotFilter : uint8_t
	{
		All = 0,
		Solid,
		Trigger
	};

	// What an owner entity should have in the simulation.
	struct OwnerPlan
	{
		bool Exists = false;
		RecordType Type = RecordType::Static;
		std::vector<ColliderSource> Sources; // in slot order: own colliders, then descendants'
	};

	// A Jolt body's shape built from colliders.
	struct BuiltShape
	{
		JPH::RefConst<JPH::Shape> Shape;     // null: no collider could be built
		JPH::RefConst<JPH::Shape> MassShape; // the solid part (rigidbodies)
		std::vector<ColliderSlot> Slots;
		bool IsSensor = false;
		bool HasMixedTriggers = false;
		bool HasNonConvexMesh = false;
	};

	class JoltScene
	{
	public:
		JoltScene(Scene& scene, const PhysicsSceneSpecification& specification);
		~JoltScene();

		JoltScene(const JoltScene&) = delete;
		JoltScene& operator=(const JoltScene&) = delete;

		// --- Lifecycle (JoltScene.cpp) --------------------------------------------------------------
		void Start();
		void Stop();
		void Step(float fixedTimestep);
		// Transforms of interpolated bodies show a pose between the last two simulated ones (Interpolate,
		// once per frame), and the simulated pose while the fixed steps run (ShowSimulatedPoses before each,
		// ShowRenderedPoses after the last puts back what they showed).
		void ShowSimulatedPoses();
		void ShowRenderedPoses();
		void Interpolate(float alpha);
		void OnEntityDestroyed(Entity entity);

		// --- Structure (JoltSceneStructure.cpp) -----------------------------------------------------
		// Tracks every entity with physics components (Start).
		void ScanStructure();
		// Re-resolves the entities the scene reported since the last step (O(changes), no polling).
		void ProcessStructureChanges();
		// Brings one entity's tracking up to date; marks the owners it leaves or joins dirty.
		void RefreshTracking(entt::entity entity);
		// Scene notifications: the entity's owner or activity may have changed (QueueEntity), or those of
		// every physics entity in its subtree (QueueSubtree: reparenting, a rigidbody or character added
		// or removed above colliders).
		void QueueEntity(entt::entity entity);
		void QueueSubtree(entt::entity root);
		// An entity became active or inactive in the hierarchy: only tracked entities matter (the scene
		// reports every entity whose state changed, descendants included).
		void QueueActivityChange(entt::entity entity);
		// EnTT construct/destroy signals of the physics components (connected while running): catch every
		// way a component comes or goes, raw registry calls included.
		void ConnectComponentSignals();
		void DisconnectComponentSignals();
		void OnColliderComponentChanged(entt::registry& registry, entt::entity entity);
		void OnOwnerComponentChanged(entt::registry& registry, entt::entity entity);
		void DetectShapeChanges();
		void ApplyStructuralChanges();
		void MarkDirty(UUID owner);
		// The owner of an entity's colliders: the nearest rigidbody at or above it (not past a character
		// controller), else the entity itself; and whether the entity is active in the hierarchy.
		std::pair<UUID, bool> ResolveOwner(entt::entity entity) const;
		OwnerPlan PlanOwner(UUID owner);
		// Creates the record and its bodies. Without batches the bodies are added right away;
		// `initialPose` replaces the transform's pose (recreated rigidbodies keep their simulated pose).
		void BuildOwner(UUID owner, const OwnerPlan& plan, std::vector<JPH::BodyID>* staticBatch, std::vector<JPH::BodyID>* activeBatch, const Pose* initialPose = nullptr);
		// Brings an owner's record in line with its plan: creates, rebuilds shapes in place, recreates or
		// destroys bodies. Exit events of removed bodies go to `exits`.
		void UpdateOwner(UUID owner, std::vector<QueuedContactEvent>& exits);
		void DestroyRecord(BodyRecord& record, std::vector<QueuedContactEvent>& exits);
		void RemoveJoltBody(JoltBody& body, std::vector<QueuedContactEvent>& exits);
		void MarkSlotsDead(UUID owner, UUID collider);
		// The shape of the sources selected by `filter`; assigns their SlotIndex.
		BuiltShape BuildShape(const BodyRecord& record, std::vector<ColliderSource>& sources, const glm::vec3& ownerScale, BodyKind kind, SlotFilter filter);
		bool CreateJoltBody(BodyRecord& record, JoltBody& body, const BuiltShape& shape, const Pose& pose, std::vector<JPH::BodyID>* batch);
		// SetShape on an existing body (same motion type and flags).
		void ReplaceShape(BodyRecord& record, JoltBody& body, const BuiltShape& shape);
		void ApplyMassProperties(BodyRecord& record);

		// --- Synchronization (JoltSceneSync.cpp) ----------------------------------------------------
		void SyncRigidbodyFields();
		void SyncTransforms(float fixedTimestep);
		void WriteBack();
		void WriteWorldPose(BodyRecord& record, const Pose& pose);
		// Fills WriteOrder with the interpolating records whose transform nobody edited since physics last
		// wrote it, parents first. An edited transform wins: its record stops interpolating, and the next
		// step moves the body there.
		void CollectInterpolating();
		// The owner's local transform for a world pose (false, with a warning, under a degenerate parent).
		bool WorldToLocal(BodyRecord& record, const Pose& world, Pose& outLocal);
		void SetMotionKind(BodyRecord& record, BodyKind kind);
		void UpdateLayer(BodyRecord& record, uint32_t layer);

		// --- Characters (JoltSceneCharacters.cpp) ---------------------------------------------------
		void CreateCharacter(BodyRecord& record);
		void RebuildCharacterShape(BodyRecord& record);
		CollisionFlags MoveCharacter(BodyRecord& record, const glm::vec3& displacement, float deltaTime);
		void SyncCharacterTeleport(BodyRecord& record);
		// Puts the character where its transform was edited to.
		void PlaceCharacter(BodyRecord& record, const glm::vec3& position);
		// Carries the character along with the ground it stood on after its last move; returns how far that
		// ground sank (zero or negative), for the character's own move to follow.
		float RideGround(BodyRecord& record, float deltaTime);
		// Remembers the ground the character stands on now, for the next RideGround.
		void UpdateGround(BodyRecord& record);

		// --- Events (JoltSceneEvents.cpp) -----------------------------------------------------------
		void ProcessContacts();
		void OnContactFound(const RawContact& contact, float normalImpulse);
		void OnContactLost(const SubShapeKey& key);
		// Exit events (to `out`) for the pairs that only touched through `body`.
		void RemovePairsOfBody(const JoltBody& body, std::vector<QueuedContactEvent>& out);
		void RemovePairsOfEntity(UUID entity, std::vector<QueuedContactEvent>& out);
		// After a shape rebuild: the body's contacts are found again in the next step (Exit if not).
		void SuspendPairsOfBody(const JoltBody& body);
		// Drops the body's sub-shape contacts; the pairs they belonged to, sorted.
		std::vector<PairKey> DetachContactsOfBody(uint32_t bodyKey);
		void QueueEvent(const PairKey& key, const PairState& pair, ContactPhase phase, float normalImpulse, std::vector<QueuedContactEvent>& out) const;
		// The only writers of SubShapeContacts and Pairs: they keep the indexes below in step.
		void AddSubShapeContact(const SubShapeKey& key, const PairKey& pair);
		void EraseSubShapeContact(const SubShapeKey& key);
		PairState& FindOrAddPair(const PairKey& key);
		void SetPairBodies(const PairKey& key, PairState& pair, uint32_t bodyA, uint32_t bodyB);
		void ErasePair(const PairKey& key);
		void Dispatch(std::vector<QueuedContactEvent>& events);
		void ClearContactState();
		ContactEventMask GetEventMask(UUID entity) const;
		void RefreshEventMask(BodyRecord& record);

		// --- Joints (JoltSceneJoints.cpp) -----------------------------------------------------------
		// Records new joint components, drops removed ones and brings every constraint up to date: creates
		// it once both bodies exist, rebuilds it when its bodies or frames changed, updates limits, motors and
		// springs in place. After the bodies (ApplyStructuralChanges, SyncTransforms).
		void SyncJoints();
		void SyncJoint(JointRecord& record);
		// Joints whose constraint force or torque passed their break limits in the last Update.
		void CheckJointBreaks(float fixedTimestep);
		void DispatchJointBreaks();
		// Removes the constraints that use a body; called before the body is removed or reshaped (Jolt
		// constraints hold Body pointers). The joints are made again at the next SyncJoints.
		void DetachJointsOfBody(JPH::BodyID body);
		void RemoveConstraint(JointRecord& record);
		void RemoveAllJoints();

		// --- Helpers --------------------------------------------------------------------------------
		Entity GetEntity(UUID id) const;
		BodyRecord* FindRecord(UUID owner) const;
		JoltBody* FindBody(JPH::BodyID id) const;
		// The current world matrix of an entity (never the stale cache).
		glm::mat4 GetWorld(entt::entity entity) const;
		// Number of ancestors (transform writes go parents first).
		uint32_t GetDepth(entt::entity entity) const;
		bool IsBodyActive(uint32_t bodyKey) const;
		uint32_t GetLayer(entt::entity entity, UUID owner);
		float ClampMass(float mass, UUID owner);
		float ClampDamping(float damping, UUID owner);
		void WarnOnce(UUID entity, PhysicsWarning warning, std::string_view message);
		// Invalid input to a public API: at most once per second of simulation per API.
		void WarnRateLimited(std::string_view api, std::string_view message) const;
		void AssertMainThread() const;
		JPH::BodyInterface& GetBodyInterface() { return System->GetBodyInterface(); }
		const JPH::BodyInterface& GetBodyInterface() const { return System->GetBodyInterface(); }
	public:
		Scene& SceneRef;
		PhysicsSceneSpecification Specification;
		std::thread::id MainThread;

		// Jolt requires the filters and the listener to outlive the PhysicsSystem (declared first,
		// destroyed last).
		JoltBroadPhaseLayerInterface BroadPhaseLayers;
		JoltObjectVsBroadPhaseLayerFilter ObjectVsBroadPhaseFilter;
		JoltObjectLayerPairFilter PairFilter;
		JoltContactListener Listener;
		Scope<JPH::TempAllocator> TempAllocator;
		Scope<JPH::PhysicsSystem> System;

		bool Running = false;
		uint64_t StepCount = 0;
		bool ShowsSimulatedPoses = false; // between ShowSimulatedPoses and ShowRenderedPoses
		float LastFixedTimestep = 1.0f / 60.0f;

		std::map<UUID, Scope<BodyRecord>> Records; // ordered: Jolt calls in UUID order (determinism)
		std::unordered_map<uint32_t, JoltBody*> Bodies; // by BodyID::GetIndexAndSequenceNumber()

		std::unordered_map<entt::entity, TrackedEntity> Tracked;
		std::set<UUID> DirtyOwners;
		// Reported by scene notifications and component signals, processed at the next step.
		std::unordered_set<entt::entity> PendingEntities;
		std::vector<entt::entity> PendingSubtrees;
		bool SignalsConnected = false;
		uint32_t LastStructureChecks = 0; // entities re-resolved by the last step (introspection)

		std::vector<IPhysicsContactHandler*> Handlers;
		std::unordered_map<UUID, ContactEventMask> EventMasks;
		std::unordered_map<SubShapeKey, PairKey, SubShapeKeyHash> SubShapeContacts;
		std::unordered_map<PairKey, PairState, PairKeyHash> Pairs;
		// Indexes of the two maps above: removing a body or an entity visits only its own contacts and
		// pairs, never every tracked pair.
		std::unordered_map<uint32_t, std::unordered_set<SubShapeKey, SubShapeKeyHash>> ContactsOfBody;
		std::unordered_map<PairKey, std::unordered_set<SubShapeKey, SubShapeKeyHash>, PairKeyHash> ContactsOfPair;
		std::unordered_map<UUID, std::unordered_set<PairKey, PairKeyHash>> PairsOfEntity;
		std::unordered_map<uint32_t, std::unordered_set<PairKey, PairKeyHash>> PairsOfBody; // by PairState::BodyA/BodyB
		std::vector<QueuedContactEvent> Events;

		// Joints by (entity, type): ordered, so constraints are made and checked in a fixed order.
		std::map<std::pair<UUID, JointType>, JointRecord> Joints;
		JPH::Ref<JoltJointCollisionFilter> JointFilter;
		std::vector<PendingJointBreak> PendingBreaks;

		// Scratch buffers reused every step (no per-step allocations in the steady state).
		std::vector<std::pair<uint32_t, BodyRecord*>> WriteOrder;
		std::vector<JPH::BodyID> BodyScratch;
		std::vector<entt::entity> EntityScratch;

		std::set<std::pair<UUID, PhysicsWarning>> Warned;
		mutable std::unordered_map<std::string, uint64_t> RateLimitedWarnings;
	};

	// Effective motion of a rigidbody: kinematic when asked or when every axis is frozen.
	BodyKind GetRigidbodyKind(const RigidbodyComponent& rigidbody);
	bool AreAllAxesFrozen(const RigidbodyComponent& rigidbody);
	// World-space axes a dynamic rigidbody may move and rotate along (Jolt locks world axes, like Unity).
	JPH::EAllowedDOFs GetAllowedDOFs(const RigidbodyComponent& rigidbody);
	// The shape's mass properties scaled to `mass`; shapes without volume (meshes, flat boxes) use a
	// box of their bounds.
	JPH::MassProperties ComputeMassProperties(const JPH::Shape& shape, float mass);
	// Bitwise equality: NaN fields compare equal to themselves, so they do not trigger rebuilds forever.
	bool BitEqual(const glm::mat4& a, const glm::mat4& b);

}
