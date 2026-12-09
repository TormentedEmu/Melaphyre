#include "mppch.h"
#include "PhysicsSetup.h"

#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	namespace {

		struct ColliderCount
		{
			uint32_t Solid = 0;
			uint32_t Trigger = 0;

			void Add(bool trigger) { (trigger ? Trigger : Solid)++; }
			bool IsEmpty() const { return Solid == 0 && Trigger == 0; }
		};

		void CountColliders(const entt::registry& registry, entt::entity entity, ColliderCount& count)
		{
			if (const auto* box = registry.try_get<BoxColliderComponent>(entity))
				count.Add(box->IsTrigger);
			if (const auto* sphere = registry.try_get<SphereColliderComponent>(entity))
				count.Add(sphere->IsTrigger);
			if (const auto* capsule = registry.try_get<CapsuleColliderComponent>(entity))
				count.Add(capsule->IsTrigger);
			if (const auto* mesh = registry.try_get<MeshColliderComponent>(entity))
				count.Add(mesh->IsTrigger);
		}

		// The colliders of a rigidbody's body: its own and those of its active descendants, down to the next
		// rigidbody or character controller (they own theirs).
		ColliderCount CountBodyColliders(const Scene& scene, entt::entity owner)
		{
			const entt::registry& registry = scene.GetRegistry();
			ColliderCount count;
			CountColliders(registry, owner, count);
			std::vector<entt::entity> stack;
			const auto pushChildren = [&](entt::entity parent) {
				for (UUID id : registry.get<RelationshipComponent>(parent).Children)
				{
					if (const Entity child = scene.GetEntityByUUID(id))
						stack.push_back(child.GetHandle());
				}
			};
			pushChildren(owner);
			for (size_t visited = 0; !stack.empty() && visited <= scene.GetEntityCount(); visited++)
			{
				const entt::entity entity = stack.back();
				stack.pop_back();
				if (!registry.get<EntityInfoComponent>(entity).Active || registry.any_of<RigidbodyComponent, CharacterControllerComponent>(entity))
					continue;
				CountColliders(registry, entity, count);
				pushChildren(entity);
			}
			return count;
		}

		// The rigidbody whose body holds an entity's colliders: its own, else the nearest ancestor's, unless a
		// character controller comes first (colliders under one are static).
		const RigidbodyComponent* FindBodyRigidbody(const Scene& scene, entt::entity entity)
		{
			const entt::registry& registry = scene.GetRegistry();
			entt::entity current = entity;
			for (size_t depth = 0; depth <= scene.GetEntityCount(); depth++)
			{
				if (const auto* rigidbody = registry.try_get<RigidbodyComponent>(current))
					return rigidbody;
				if (registry.all_of<CharacterControllerComponent>(current))
					return nullptr;
				const UUID parent = registry.get<RelationshipComponent>(current).Parent;
				const Entity parentEntity = parent.IsValid() ? scene.GetEntityByUUID(parent) : Entity();
				if (!parentEntity)
					return nullptr;
				current = parentEntity.GetHandle();
			}
			return nullptr;
		}

		bool IsDynamic(const RigidbodyComponent& rigidbody)
		{
			// Every axis frozen is simulated as kinematic.
			const bool frozen = glm::all(rigidbody.FreezePosition) && glm::all(rigidbody.FreezeRotation);
			return !rigidbody.IsKinematic && !frozen;
		}

	}

	std::vector<PhysicsSetupNote> GetPhysicsSetupNotes(Entity entity)
	{
		std::vector<PhysicsSetupNote> notes;
		if (!entity.IsValid())
			return notes;
		const Scene& scene = *entity.GetScene();
		const entt::registry& registry = scene.GetRegistry();
		const entt::entity handle = entity.GetHandle();

		const auto* rigidbody = registry.try_get<RigidbodyComponent>(handle);
		ColliderCount own;
		CountColliders(registry, handle, own);
		if (registry.all_of<CharacterControllerComponent>(handle))
		{
			if (rigidbody || !own.IsEmpty())
				notes.push_back({ "CharacterController", "A Character Controller is its own collider: the Rigidbody and the colliders of this entity are ignored. Remove them." });
			return notes;
		}

		if (rigidbody)
		{
			const ColliderCount body = CountBodyColliders(scene, handle);
			if (body.Solid == 0)
			{
				std::string message = body.Trigger > 0 ? "Only trigger colliders on this entity and its children: triggers report overlaps and stop nothing" : "No collider on this entity or its children: nothing can touch this body";
				const bool falls = IsDynamic(*rigidbody) && rigidbody->UseGravity && !rigidbody->FreezePosition.y;
				message += falls ? ", and gravity pulls it through the floor." : ".";
				message += " Add a Box, Sphere, Capsule or Mesh Collider.";
				notes.push_back({ "Rigidbody", std::move(message) });
			}
		}

		if (const auto* mesh = registry.try_get<MeshColliderComponent>(handle); mesh && !mesh->Convex)
		{
			const RigidbodyComponent* owner = FindBodyRigidbody(scene, handle);
			if (mesh->IsTrigger)
				notes.push_back({ "MeshCollider", "A mesh trigger is always convex: the mesh's convex hull is used. Tick Convex to see that shape." });
			else if (owner && IsDynamic(*owner))
				notes.push_back({ "MeshCollider", "A mesh collider of a dynamic Rigidbody must be convex: the mesh's convex hull is used. Tick Convex to see that shape, or build the body from Box, Sphere and Capsule Colliders." });
		}
		return notes;
	}

}
