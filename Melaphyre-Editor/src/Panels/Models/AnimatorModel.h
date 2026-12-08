#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Asset/AssetTypes.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Melaphyre {

	class AssetManagerBase;
	class Entity;

	// Where the Animator card's Create Controller puts a new controller.
	struct AnimatorControllerTarget
	{
		std::string Path;      // project-relative, a free name ("Assets/Models/Hero.controller")
		AssetHandle Model = 0; // the model the entity was instantiated from; 0 when none was found
		std::string ModelName; // its file name ("Hero.glb")
		size_t ClipCount = 0;  // the model's animation clips: the new controller's states
	};

	// The logic behind the Animator card's Create Controller without ImGui (Docs/Design/Animation.md §11):
	// which model an animated entity came from, where its new controller goes and what it starts with.
	class AnimatorModel
	{
	public:
		// The Model asset an entity was instantiated from: the model file that owns the skeleton or mesh of
		// the nearest skinned mesh renderer in the entity's subtree (the entity first, then breadth-first);
		// without one, the nearest mesh renderer's model that has clips, else the nearest mesh renderer's
		// model. Subtrees of other Animators (props attached to bones) are left out. 0 when no renderer there
		// comes from a model.
		static AssetHandle FindSourceModel(const AssetManagerBase& assets, const Entity& entity);
		// The animation clips of a model file (its AnimationClip sub-assets); 0 for anything else.
		static size_t GetClipCount(const AssetManagerBase& assets, AssetHandle model);
		// "<model or entity name>.controller" under a free name: next to the source model, else in
		// `fallbackFolder` when it is an existing folder under Assets (the Project browser's), else in Assets.
		static AnimatorControllerTarget GetControllerTarget(const AssetManagerBase& assets, const std::filesystem::path& projectDirectory, const Entity& entity, std::string_view fallbackFolder);
		// animation.createController's values for a model: one state per clip, in the model's order (named
		// after the clips, made unique), and the default state ChooseDefaultState picks. Empty without a
		// model or clips.
		static Json MakeControllerValues(AssetManagerBase& assets, AssetHandle model);
		// Create Controller's tooltip for a target: the file it makes and the model's clips it takes.
		static std::string DescribeTarget(const AnimatorControllerTarget& target);
		// The state an Animator should start in: one named "Idle" (any case), else the first with "idle" as a
		// word of its name ("Sword_Idle", "SwordIdle", "NPCIdle"; not "Sidle"), else the first; "" without
		// states.
		static std::string ChooseDefaultState(std::span<const std::string> names);
	};

}
