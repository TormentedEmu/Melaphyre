#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

#include <cstddef>
#include <filesystem>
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
	// which model an animated entity came from and where its new controller goes. What it starts with is
	// animation.createController's `fromModel` (ControllerFromModel).
	class AnimatorModel
	{
	public:
		// The Model asset an entity was instantiated from: the model file that owns the skeleton or mesh of
		// the nearest skinned mesh renderer in the entity's subtree (the entity first, then breadth-first);
		// without one, the nearest mesh renderer's model that has clips, else the nearest mesh renderer's
		// model. Subtrees of other Animators (props attached to bones) are left out. 0 when no renderer there
		// comes from a model.
		static AssetHandle FindSourceModel(const AssetManagerBase& assets, const Entity& entity);
		// "<model or entity name>.controller" under a free name: next to the source model, else in
		// `fallbackFolder` when it is an existing folder under Assets (the Create menus' folder), else in Assets.
		static AnimatorControllerTarget GetControllerTarget(const AssetManagerBase& assets, const std::filesystem::path& projectDirectory, const Entity& entity, std::string_view fallbackFolder);
		// Create Controller's tooltip for a target: the file it makes and the model's clips it takes.
		static std::string DescribeTarget(const AnimatorControllerTarget& target);
	};

}
