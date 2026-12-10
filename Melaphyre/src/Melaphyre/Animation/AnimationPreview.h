#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Scene/Entity.h"

#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class Scene;

	// Finds the entities an animation channel targets (Docs/Design/Animation.md §5.3): the name path from
	// the Animator's entity, else the unique descendant with the path's last name (clips from another
	// file of the same rig). Built per binding; the descendant names are collected on the first miss.
	class AnimationTargetResolver
	{
	public:
		AnimationTargetResolver(Scene& scene, Entity root);

		// The target of `path` (node names, the model's root node first), or an invalid entity.
		Entity Resolve(const std::vector<std::string>& path);
	private:
		void CollectNames();
	private:
		Scene& m_Scene;
		Entity m_Root;
		bool m_NamesCollected = false;
		std::unordered_map<std::string, entt::entity> m_ByName;
		std::unordered_set<std::string> m_Ambiguous;
	};

	// The edit-mode pose preview (Docs/Design/Animation.md §9): poses an Animator's subtree with one state
	// of its controller at a time, through the world matrices only (WorldTransformComponent, runtime data
	// recomputed from the local transforms by the next UpdateWorldTransforms), so the scene, its files and
	// its undo history never change. Call it after the scene's world transforms were updated.
	class AnimationPreview
	{
	public:
		// Poses `animator` with `state` (empty: the controller's default state) at `time` seconds of the
		// state (its speed applies; looping states wrap). Errors name what is missing.
		static Result<void> Apply(Scene& scene, Entity animator, std::string_view state, float time);
		// Poses every active Animator but `except` with the first frame of its controller's default state, as it
		// will stand when the game starts; returns those posed. Animators without a controller or clip, or whose
		// assets are still being imported, keep their stored pose, and so does one with a bone in `selection`:
		// a bone somebody edits stands where its transform says.
		static std::vector<Entity> ApplyDefaultPoses(Scene& scene, Entity except, std::span<const UUID> selection);
		// The seconds one play of a state lasts (its clip's length over its speed); errors as Apply.
		static Result<float> GetStateLength(Entity animator, std::string_view state);
	};

}
