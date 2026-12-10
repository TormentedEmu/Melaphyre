#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Physics/CollisionMatrix.h"
#include "Melaphyre/Physics/PhysicsTypes.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class JoltScene;

	struct PhysicsSceneSpecification
	{
		glm::vec3 Gravity = glm::vec3(0.0f, -9.81f, 0.0f);
		CollisionMatrix Matrix;                // all layers collide by default
		bool QueriesHitTriggers = true;        // Unity's Physics.queriesHitTriggers
		uint32_t MaxBodies = 65536;
		uint32_t MaxBodyPairs = 65536;
		uint32_t MaxContactConstraints = 10240;
		uint32_t TempAllocatorBytes = 16 * 1024 * 1024;
		int32_t CollisionSteps = 1;            // sub-steps per fixed step
		float FixedTimestep = 1.0f / 60.0f;    // fallback time step for character moves

		// The active project's physics settings, or the defaults when no project is active.
		static PhysicsSceneSpecification FromActiveProject();
		static PhysicsSceneSpecification FromSettings(const PhysicsSettings& settings);
	};

	enum class PhysicsBodyType : uint8_t
	{
		Static = 0,
		Kinematic,
		Dynamic,
		Character
	};

	// What the simulation holds for an entity that owns a body (introspection for tools and tests).
	struct PhysicsBodyInfo
	{
		PhysicsBodyType Type = PhysicsBodyType::Static;
		bool HasSolidBody = false;   // a body with solid colliders (or the moving/character body)
		bool HasTriggerBody = false; // the separate sensor of a static entity's triggers
		bool IsSensor = false;       // the moving body consists of triggers only
		uint32_t ColliderCount = 0;  // colliders in the entity's bodies (descendants included)
		uint32_t Layer = 0;
		bool IsActive = false;       // awake (static bodies never are)
		float Mass = 0.0f;           // dynamic and kinematic bodies
		glm::vec3 Position = glm::vec3(0.0f);     // simulation pose of the body origin (the entity)
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 CenterOfMass = glm::vec3(0.0f); // world space
	};

	// What a joint does in the simulation (introspection for scripts, tools and tests).
	struct JointState
	{
		bool Connected = false; // the constraint exists (its bodies are simulated)
		// Magnitudes of what the constraint applied in the last step (what BreakForce and BreakTorque test).
		float Force = 0.0f;  // newtons
		float Torque = 0.0f; // newton metres
		// Hinge: degrees from the orientation it was created in; SwingTwist: 0.
		float Angle = 0.0f;
		// Slider: metres along the axis from the start; Distance: the anchors' distance; others 0.
		float Position = 0.0f;
	};

	// The physics world of one running scene (Docs/Architecture.md §4.9, Docs/Design/Physics.md): a
	// Jolt PhysicsSystem with bodies built from the scene's Rigidbody, collider and CharacterController
	// components, stepped in the scene's fixed loop. Created by the SceneSystemRegistry in Play and
	// Simulate mode. Every method is main-thread only.
	//
	// Bodies follow component changes at the next fixed step: added/removed components, activation,
	// reparenting, collider fields, scale and layer changes. Structural changes (components, activation,
	// parents) arrive as scene notifications and component signals, so a step costs O(changes) for them;
	// fields, scale and transforms are compared bitwise per body (structs may be written directly).
	// Dynamic bodies write their pose back to
	// the TransformComponent after each step (interpolated for rendering when Interpolate is set);
	// kinematic bodies follow transform edits; editing a dynamic body's transform teleports it.
	class PhysicsScene final : public ISceneSystem
	{
	public:
		static constexpr std::string_view SystemName = "Physics";
		// After systems whose fixed and late updates must precede the physics step and the render
		// interpolation (scripting).
		static constexpr int32_t SystemOrder = 500;

		PhysicsScene(Scene& scene, const PhysicsSceneSpecification& specification);
		~PhysicsScene() override;

		PhysicsScene(const PhysicsScene&) = delete;
		PhysicsScene& operator=(const PhysicsScene&) = delete;

		// The physics scene of a running scene, or null (not running, or physics unavailable).
		static PhysicsScene* Get(const Scene& scene);

		// --- ISceneSystem ---------------------------------------------------------------------------
		void OnRuntimeStart() override;
		void OnRuntimeStop() override;
		// Interpolate bodies: while the fixed steps run their transforms show the simulated pose, which a
		// script adds a step's motion to; from the frame's OnUpdate on, a pose interpolated for rendering
		// (alpha = the scene's fixed-step alpha), so a camera that follows one is never a frame behind.
		void OnBeforeFixedUpdate(Timestep fixedTimestep) override;
		void OnFixedUpdate(Timestep fixedTimestep) override;
		void OnAfterFixedUpdates() override;
		void OnEntityDestroyed(Entity entity) override;
		void OnEntityActiveChanged(Entity entity) override;
		void OnEntityParentChanged(Entity entity) override;

		// Writes poses interpolated between the last two fixed steps (alpha in [0, 1]) to the transforms
		// of Interpolate bodies. Called by OnAfterFixedUpdates; public for tools and tests.
		void Interpolate(float alpha);

		// --- World settings -------------------------------------------------------------------------
		glm::vec3 GetGravity() const;
		void SetGravity(const glm::vec3& gravity);
		// Unity's Physics.GetIgnoreLayerCollision/IgnoreLayerCollision (inverted); applies next step.
		bool GetLayerCollision(uint32_t layerA, uint32_t layerB) const;
		void SetLayerCollision(uint32_t layerA, uint32_t layerB, bool collide);
		bool GetQueriesHitTriggers() const;
		void SetQueriesHitTriggers(bool hitTriggers);

		// --- Contact events -------------------------------------------------------------------------
		// Handlers are not owned and must be removed before they are destroyed.
		void AddContactHandler(IPhysicsContactHandler& handler);
		void RemoveContactHandler(IPhysicsContactHandler& handler);
		// Which events the entity's colliders and rigidbody want (default: all). Takes effect at the
		// next step; contacts already in progress keep their state.
		void SetContactEventMask(Entity entity, ContactEventMask mask);
		ContactEventMask GetContactEventMask(Entity entity) const;

		// --- Queries (results sorted deterministically; colliders added this frame appear next step) -
		// The closest hit. maxDistance may be infinite (clamped to 100 km). Rays that start inside a
		// collider do not hit it; back faces of mesh colliders are ignored.
		bool Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask = AllPhysicsLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
		// The closest hit of every body along the ray, nearest first. Returns the number of hits.
		uint32_t RaycastAll(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, std::vector<RaycastHit>& outHits, uint32_t layerMask = AllPhysicsLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
		// A sphere swept along the ray; colliders it overlaps at the start are not reported.
		bool SphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask = AllPhysicsLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
		// Entities whose colliders overlap the volume, each once, sorted by UUID.
		uint32_t OverlapSphere(const glm::vec3& center, float radius, std::vector<Entity>& outEntities, uint32_t layerMask = AllPhysicsLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
		uint32_t OverlapBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation, std::vector<Entity>& outEntities, uint32_t layerMask = AllPhysicsLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;

		// --- Rigidbody API (entities with a Rigidbody that has a body; otherwise a warning and false) -
		bool AddForce(Entity entity, const glm::vec3& force, ForceMode mode = ForceMode::Force);
		bool AddForceAtPosition(Entity entity, const glm::vec3& force, const glm::vec3& position, ForceMode mode = ForceMode::Force);
		bool AddTorque(Entity entity, const glm::vec3& torque, ForceMode mode = ForceMode::Force);
		// Velocities of the center of mass. Setters only affect dynamic bodies (Unity ignores velocity
		// writes on kinematic rigidbodies).
		glm::vec3 GetLinearVelocity(Entity entity) const;
		bool SetLinearVelocity(Entity entity, const glm::vec3& velocity);
		glm::vec3 GetAngularVelocity(Entity entity) const;
		bool SetAngularVelocity(Entity entity, const glm::vec3& velocity);
		// Moves the body at the next step: kinematic bodies sweep there (pushing dynamic bodies), dynamic
		// bodies are placed there.
		bool MovePosition(Entity entity, const glm::vec3& position);
		bool MoveRotation(Entity entity, const glm::quat& rotation);
		bool Sleep(Entity entity);
		bool WakeUp(Entity entity);
		bool IsSleeping(Entity entity) const;

		// --- Character controller -------------------------------------------------------------------
		// Moves the character by `displacement` now (collide and slide, steps, slopes) and writes the
		// entity's transform; first along with the ground it stands on, when that moved since its last Move
		// (CharacterControllerComponent::RideMovingGround). `deltaTime` is the time the move covers (it sets
		// the character's velocity and the push applied to bodies); without it the fixed step is used inside
		// OnFixedUpdate (Scene::IsInFixedUpdate) and the scene's last frame time elsewhere.
		CollisionFlags MoveCharacter(Entity entity, const glm::vec3& displacement);
		CollisionFlags MoveCharacter(Entity entity, const glm::vec3& displacement, float deltaTime);
		bool IsCharacterGrounded(Entity entity) const;
		// Velocity of the last Move, relative to the ground the character rides.
		glm::vec3 GetCharacterVelocity(Entity entity) const;
		// Velocity of the ground the last Move ended on, where the character stands (zero in the air).
		glm::vec3 GetCharacterGroundVelocity(Entity entity) const;

		// --- Joints (Docs/Design/Joints.md) ----------------------------------------------------------
		// The state of the entity's joint of `type`, or std::nullopt when the entity has no such joint.
		// Joint changes (new components, edits) take effect at the next step.
		std::optional<JointState> GetJointState(Entity entity, JointType type) const;
		// Joints with a constraint in the Jolt world.
		uint32_t GetJointCount() const;

		// --- Introspection --------------------------------------------------------------------------
		std::optional<PhysicsBodyInfo> GetBodyInfo(Entity entity) const;
		// Bodies in the Jolt world (solid, trigger and character bodies).
		uint32_t GetBodyCount() const;
		// Entities whose owner and activity the last step re-resolved because the scene reported a
		// possible change (0 in a step without structural changes).
		uint32_t GetLastStructureCheckCount() const;
		Scene& GetScene() const;
	private:
		Scope<JoltScene> m_Scene;
	};

}
