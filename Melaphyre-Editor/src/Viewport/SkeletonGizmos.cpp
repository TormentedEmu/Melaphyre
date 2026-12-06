#include "SkeletonGizmos.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace Melaphyre::SkeletonGizmos {

	namespace {

		// Bone pairs already drawn: renderers of one character usually share its skeleton.
		using DrawnBones = std::set<std::pair<uint64_t, uint64_t>>;

		size_t AddRendererBones(Scene& scene, const SkinnedMeshRendererComponent& renderer, DebugDrawList& lines, DrawnBones& drawn)
		{
			const Ref<Skeleton> skeleton = AssetManager::GetAsset<Skeleton>(renderer.Skeleton);
			if (!skeleton)
				return 0;
			const std::vector<SkeletonJoint>& joints = skeleton->GetJoints();
			const size_t count = std::min(joints.size(), renderer.Bones.size());
			const auto position = [&](size_t joint) -> std::optional<glm::vec3> {
				const Entity bone = scene.GetEntityByUUID(renderer.Bones[joint]);
				const WorldTransformComponent* world = bone ? bone.TryGetComponent<WorldTransformComponent>() : nullptr;
				return world ? std::optional<glm::vec3>(glm::vec3(world->Matrix[3])) : std::nullopt;
			};
			size_t added = 0;
			for (size_t joint = 0; joint < count; joint++)
			{
				const int32_t parent = joints[joint].Parent;
				if (parent < 0 || static_cast<size_t>(parent) >= count)
					continue;
				const std::optional<glm::vec3> from = position(static_cast<size_t>(parent));
				const std::optional<glm::vec3> to = position(joint);
				if (!from || !to || !drawn.emplace(static_cast<uint64_t>(renderer.Bones[static_cast<size_t>(parent)]), static_cast<uint64_t>(renderer.Bones[joint])).second)
					continue;
				lines.AddLine(*from, *to, BoneColor, BoneWidth, false);
				added++;
			}
			return added;
		}

	}

	size_t AddBones(Scene& scene, const Entity& entity, DebugDrawList& lines)
	{
		DrawnBones drawn;
		size_t added = 0;
		if (const SkinnedMeshRendererComponent* skinned = entity.TryGetComponent<SkinnedMeshRendererComponent>())
			added += AddRendererBones(scene, *skinned, lines, drawn);
		if (!entity.HasComponent<AnimatorComponent>())
			return added;
		std::vector<UUID> queue = entity.GetComponent<RelationshipComponent>().Children;
		for (size_t head = 0; head < queue.size() && head <= scene.GetEntityCount(); head++)
		{
			const Entity descendant = scene.GetEntityByUUID(queue[head]);
			if (!descendant)
				continue;
			if (const SkinnedMeshRendererComponent* skinned = descendant.TryGetComponent<SkinnedMeshRendererComponent>())
				added += AddRendererBones(scene, *skinned, lines, drawn);
			const std::vector<UUID>& children = descendant.GetComponent<RelationshipComponent>().Children;
			queue.insert(queue.end(), children.begin(), children.end());
		}
		return added;
	}

}
