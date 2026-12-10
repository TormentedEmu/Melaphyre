#pragma once

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/ImportSettings.h"

#include <glm/glm.hpp>

namespace Melaphyre {

	// How a model importer (glTF, FBX) treats the motion of its clips' root-motion node (Docs/Design/Animation.md
	// §6).
	struct RootMotionSettings
	{
		// The node's height stays the rest pose's in every clip: the game moves the character up and down.
		bool DropVertical = false;

		static RootMotionSettings From(const ImportSettings& settings);
		static void AddToSchema(ImportSettingsSchema& schema);

		// Applies them to the node's translation channel. `parentToModel` turns the node's parent space into
		// the model's, `rest` is the node's local translation in the rest pose.
		void Apply(AnimationChannel& translation, const glm::mat3& parentToModel, const glm::vec3& rest) const;
	};

}
