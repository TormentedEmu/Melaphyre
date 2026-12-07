#pragma once

#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Scene/Entity.h"

namespace Melaphyre {

	class Scene;

	// Turns a model into entities (Docs/Design/Assets.md §11.9): a root entity named after the model
	// with one child entity per node (local transforms as in the file), MeshRenderer components that
	// reference the model's mesh and material sub-assets, SkinnedMeshRenderer components for skinned
	// meshes (bones = the joint nodes' entities) and an Animator on the root of a model with skins or
	// clips (Docs/Design/Animation.md §3), Camera / Light components for imported cameras and
	// lights, and a LODGroup on every entity with children named "<name>_LOD<n>" (Docs/Design/Instancing.md
	// §5.3). Instances are plain entities (they are not linked to the model).
	class ModelInstantiator
	{
	public:
		// Returns the root entity (invalid only when the scene rejects the entities).
		static Entity Instantiate(Scene& scene, const Model& model);
		static Entity Instantiate(Scene& scene, const Model& model, Entity parent);
	};

}
