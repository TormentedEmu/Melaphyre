#pragma once

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"

#include <cstddef>
#include <span>
#include <string>

namespace Melaphyre {

	class AssetManagerBase;

	// An animator controller made from a model's clips (Docs/Design/Animation.md §11): what
	// animation.createController's `fromModel` (and asset.create's) creates, and so the Animator card's Create
	// Controller. Commands run between frames, so a model loaded here never stalls a frame being drawn.
	class ControllerFromModel
	{
	public:
		// The animation clips of a model file (its AnimationClip sub-assets in the registry, nothing loaded);
		// 0 for anything else.
		static size_t GetClipCount(const AssetManagerBase& assets, AssetHandle model);
		// One state per clip of the model, in the model's order (named after the clips, made unique), and the
		// default state ChooseDefaultState picks; no states for a model without clips. Fails, naming the model,
		// when `model` is not a model file, or when it has clips but cannot be loaded (the import logged why):
		// never an empty controller in place of the clips.
		static Result<AnimatorControllerData> Make(AssetManagerBase& assets, AssetHandle model);
		// The state an Animator should start in: one named "Idle" (any case), else the first with "idle" as a
		// word of its name ("Sword_Idle", "SwordIdle", "NPCIdle"; not "Sidle"), else the first; "" without
		// states.
		static std::string ChooseDefaultState(std::span<const std::string> names);
	};

}
