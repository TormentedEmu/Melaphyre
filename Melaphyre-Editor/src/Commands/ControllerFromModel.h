#pragma once

#include "Commands/CommandError.h"

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetTypes.h"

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
		// One state per clip of the model, in the model's order (named after the clips, made unique, at most
		// AnimatorControllerSerializer::MaxStates), and the default state ChooseDefaultState picks; no states for
		// a model without clips. Never an empty controller in place of clips: TypeMismatch when `model` is not a
		// model file, ImportFailed (naming the model) when it lists clips but cannot be loaded (the import logged
		// why) or loads none of them (its asset database entry is stale).
		static Expected<AnimatorControllerData> Make(AssetManagerBase& assets, AssetHandle model);
		// The state an Animator should start in: one named "Idle" (any case), else the first with "idle" as a
		// word of its name ("Sword_Idle", "SwordIdle", "NPCIdle"; not "Sidle"), else the first; "" without
		// states.
		static std::string ChooseDefaultState(std::span<const std::string> names);
	};

}
