#include "mppch.h"
#include "AnimationPreview.h"

#include "Melaphyre/Animation/AnimationSampler.h"
#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

namespace Melaphyre {

	namespace {

		Entity FindChild(Scene& scene, Entity parent, std::string_view name)
		{
			for (UUID child : parent.GetComponent<RelationshipComponent>().Children)
			{
				Entity entity = scene.GetEntityByUUID(child);
				if (entity && entity.GetName() == name)
					return entity;
			}
			return {};
		}

		struct PreviewState
		{
			const AnimatorState* State = nullptr;
			Ref<AnimationClip> Clip;
		};

		Result<PreviewState> FindState(Entity animator, std::string_view state, Ref<AnimatorController>& controller)
		{
			if (!animator || !animator.HasComponent<AnimatorComponent>())
				return Error("the entity has no Animator");
			const AssetHandle handle = animator.GetComponent<AnimatorComponent>().Controller;
			if (static_cast<uint64_t>(handle) == 0)
				return Error("'{}' has no animator controller", animator.GetName());
			controller = AssetManager::GetAsset<AnimatorController>(handle);
			if (!controller)
				return Error("the animator controller of '{}' could not be loaded", animator.GetName());
			const AnimatorControllerData& data = controller->GetData();
			PreviewState result;
			result.State = state.empty() ? data.GetEntryState() : data.FindState(state);
			if (!result.State)
				return state.empty() ? Error("the controller has no states") : Error("the controller has no state '{}'", state);
			if (static_cast<uint64_t>(result.State->Clip) == 0)
				return Error("state '{}' has no clip", result.State->Name);
			result.Clip = AssetManager::GetAsset<AnimationClip>(result.State->Clip);
			if (!result.Clip)
				return Error("the clip of state '{}' could not be loaded", result.State->Name);
			return result;
		}

	}

	AnimationTargetResolver::AnimationTargetResolver(Scene& scene, Entity root)
		: m_Scene(scene), m_Root(root)
	{
	}

	void AnimationTargetResolver::CollectNames()
	{
		m_NamesCollected = true;
		std::vector<UUID> queue = m_Root.GetComponent<RelationshipComponent>().Children;
		for (size_t head = 0; head < queue.size() && head <= m_Scene.GetEntityCount(); head++)
		{
			Entity descendant = m_Scene.GetEntityByUUID(queue[head]);
			if (!descendant)
				continue;
			if (!m_ByName.try_emplace(descendant.GetName(), descendant.GetHandle()).second)
				m_Ambiguous.insert(descendant.GetName());
			const std::vector<UUID>& children = descendant.GetComponent<RelationshipComponent>().Children;
			queue.insert(queue.end(), children.begin(), children.end());
		}
	}

	Entity AnimationTargetResolver::Resolve(const std::vector<std::string>& path)
	{
		if (path.empty() || !m_Root)
			return {};
		Entity current = m_Root;
		for (const std::string& name : path)
		{
			current = FindChild(m_Scene, current, name);
			if (!current)
				break;
		}
		if (current)
			return current;
		if (!m_NamesCollected)
			CollectNames();
		const auto found = m_ByName.find(path.back());
		if (found != m_ByName.end() && !m_Ambiguous.contains(path.back()))
			return Entity(found->second, &m_Scene);
		return {};
	}

	Result<float> AnimationPreview::GetStateLength(Entity animator, std::string_view state)
	{
		Ref<AnimatorController> controller;
		Result<PreviewState> preview = FindState(animator, state, controller);
		if (preview.IsError())
			return Error(preview.GetError());
		const float speed = preview->State->Speed;
		return speed > 0.0f ? preview->Clip->GetDuration() / speed : 0.0f;
	}

	Result<void> AnimationPreview::Apply(Scene& scene, Entity animator, std::string_view state, float time)
	{
		MP_PROFILE_FUNCTION();

		Ref<AnimatorController> controller;
		Result<PreviewState> preview = FindState(animator, state, controller);
		if (preview.IsError())
			return Error(preview.GetError());
		const AnimationClip& clip = *preview->Clip;
		const float clipTime = AnimationSampler::ClipTime(std::isfinite(time) ? time * preview->State->Speed : 0.0f, clip.GetDuration(), preview->State->Loop);

		// The posed local transforms of the bound entities (their stored pose where a channel is silent).
		std::unordered_map<entt::entity, TransformPose> posed;
		AnimationTargetResolver resolver(scene, animator);
		for (const AnimationChannel& channel : clip.GetChannels())
		{
			const Entity target = resolver.Resolve(channel.TargetPath);
			if (!target)
				continue;
			const TransformComponent& transform = target.GetComponent<TransformComponent>();
			auto [entry, inserted] = posed.try_emplace(target.GetHandle(), TransformPose{ transform.Translation, transform.Rotation, transform.Scale });
			AnimationSampler::Apply(channel, clipTime, entry->second);
		}

		// World matrices of the subtree, parents first, from the posed or stored local transforms.
		entt::registry& registry = scene.GetRegistry();
		struct Item
		{
			UUID ID;
			glm::mat4 ParentWorld;
		};
		const glm::mat4 root = registry.get<WorldTransformComponent>(animator.GetHandle()).Matrix;
		std::vector<Item> stack;
		for (UUID child : animator.GetComponent<RelationshipComponent>().Children)
			stack.push_back({ child, root });
		size_t visited = 0;
		while (!stack.empty() && visited++ <= scene.GetEntityCount())
		{
			const Item item = stack.back();
			stack.pop_back();
			const Entity entity = scene.GetEntityByUUID(item.ID);
			if (!entity)
				continue;
			glm::mat4 local = registry.get<TransformComponent>(entity.GetHandle()).GetLocalMatrix();
			if (const auto found = posed.find(entity.GetHandle()); found != posed.end())
			{
				const TransformPose& pose = found->second;
				local = glm::translate(glm::mat4(1.0f), pose.Translation) * glm::mat4_cast(pose.Rotation) * glm::scale(glm::mat4(1.0f), pose.Scale);
			}
			const glm::mat4 world = item.ParentWorld * local;
			WorldTransformComponent& cached = registry.get<WorldTransformComponent>(entity.GetHandle());
			cached.Matrix = world;
			// Not from the local transform: the next UpdateWorldTransforms() must recompute it.
			cached.Invalidate();
			for (UUID child : registry.get<RelationshipComponent>(entity.GetHandle()).Children)
				stack.push_back({ child, world });
		}
		return {};
	}

}
