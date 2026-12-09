#include "mppch.h"
#include "ColliderWireframes.h"

#include "Melaphyre/Physics/Jolt/JoltShapeCache.h"
#include "Melaphyre/Physics/Jolt/JoltSystemAccess.h"
#include "Melaphyre/Physics/PhysicsSystem.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	namespace {

		std::vector<WireLine>& SelectLines(ColliderWireframes& out, bool valid, bool trigger)
		{
			if (!valid)
				return out.Invalid;
			return trigger ? out.Trigger : out.Solid;
		}

		template<typename T>
		void AppendPrimitive(const T& collider, const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale, uint32_t segments, ColliderWireframes& out)
		{
			const EffectiveCollider effective = ComputeEffectiveCollider(collider, scale);
			AppendWireframe(effective, position, rotation, segments, SelectLines(out, effective.Valid, collider.IsTrigger));
		}

	}

	void AppendColliderWireframes(Entity entity, ColliderWireframes& out, uint32_t segments)
	{
		if (!entity.IsValid())
			return;

		const glm::mat4 world = entity.GetScene()->GetWorldTransform(entity);
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(world, position, rotation, scale);

		if (const auto* box = entity.TryGetComponent<BoxColliderComponent>())
			AppendPrimitive(*box, position, rotation, scale, segments, out);
		if (const auto* sphere = entity.TryGetComponent<SphereColliderComponent>())
			AppendPrimitive(*sphere, position, rotation, scale, segments, out);
		if (const auto* capsule = entity.TryGetComponent<CapsuleColliderComponent>())
			AppendPrimitive(*capsule, position, rotation, scale, segments, out);
		if (const auto* controller = entity.TryGetComponent<CharacterControllerComponent>())
		{
			const EffectiveCollider effective = ComputeEffectiveCharacter(*controller, scale);
			AppendWireframe(effective, position, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), segments, effective.Valid ? out.Solid : out.Invalid);
		}
		if (const auto* mesh = entity.TryGetComponent<MeshColliderComponent>())
		{
			AssetHandle handle = mesh->Mesh;
			if (static_cast<uint64_t>(handle) == 0)
			{
				if (const auto* renderer = entity.TryGetComponent<MeshRendererComponent>())
					handle = renderer->Mesh;
			}
			if (static_cast<uint64_t>(handle) == 0 || !PhysicsSystem::IsInitialized())
				return;

			const EffectiveCollider effective = ComputeEffectiveCollider(*mesh, scale);
			// What the simulation uses: the hull for convex colliders and triggers (dynamic bodies too,
			// which the outline cannot know about here).
			const CookedMeshCollider& cooked = JoltSystemAccess::GetShapeCache().Get(handle, mesh->Convex || mesh->IsTrigger);
			AppendMeshEdges(cooked.WirePositions, cooked.WireEdges, world, SelectLines(out, effective.Valid && cooked.Shape != nullptr, mesh->IsTrigger));
		}
	}

	void AppendSubtreeColliderWireframes(Entity root, ColliderWireframes& out, uint32_t segments)
	{
		if (!root.IsValid() || !root.IsActiveInHierarchy())
			return;

		const Scene& scene = *root.GetScene();
		const entt::registry& registry = scene.GetRegistry();
		std::vector<Entity> stack = { root };
		for (size_t visited = 0; !stack.empty() && visited <= scene.GetEntityCount(); visited++)
		{
			const Entity entity = stack.back();
			stack.pop_back();
			AppendColliderWireframes(entity, out, segments);
			for (UUID id : registry.get<RelationshipComponent>(entity.GetHandle()).Children)
			{
				const Entity child = scene.GetEntityByUUID(id);
				if (child && registry.get<EntityInfoComponent>(child.GetHandle()).Active)
					stack.push_back(child);
			}
		}
	}

	void AppendSceneColliderWireframes(Scene& scene, ColliderWireframes& out, uint32_t segments)
	{
		MP_PROFILE_FUNCTION();

		for (Entity entity : scene.GetEntitiesInHierarchyOrder())
		{
			if (!entity.HasComponent<BoxColliderComponent>() && !entity.HasComponent<SphereColliderComponent>() && !entity.HasComponent<CapsuleColliderComponent>() &&
				!entity.HasComponent<MeshColliderComponent>() && !entity.HasComponent<CharacterControllerComponent>())
				continue;
			if (scene.IsActiveInHierarchy(entity))
				AppendColliderWireframes(entity, out, segments);
		}
	}

}
