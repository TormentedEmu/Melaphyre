#pragma once

#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace Melaphyre {

	class Scene;

	// LOD groups (Docs/Design/Instancing.md §5) from the asset side: their bounds from the meshes of their
	// renderers, and the groups models get from nodes named "<name>_LOD<n>".
	namespace LODGroupSetup {

		// Sets the group's Size (the largest extent) and LocalReferencePoint (the centre) from the box around
		// every level's renderer meshes (nested groups' included) in the group entity's space (Unity's
		// RecalculateBounds); world
		// transforms are computed from the local ones. False, with the group unchanged, when no renderer has
		// a mesh with bounds or the group's transform cannot be inverted.
		bool RecalculateBounds(Scene& scene, Entity group);

		// The LOD level a node name ends in: "Tree_LOD1" and "tree_lod1" give 1 (Unity's convention), anything
		// else -1.
		int32_t ParseLODSuffix(std::string_view name);

		// The screen-relative heights of `levelCount` imported levels: 0.5, 0.25, ... halving, the last 0.01.
		float DefaultScreenRelativeHeight(uint32_t level, uint32_t levelCount);

		// The LOD group of `parent`'s children named "<name>_LOD<n>" when two or more n differ (several
		// names may share a level): level k (in order of n) shows the renderers (MeshRenderer,
		// SkinnedMeshRenderer) in those children's subtrees, with the default heights; at most
		// LODGroupComponent::MaxLevels levels (further ones join the last, with a warning). A descendant that
		// is a LOD group, or has "_LOD<n>" children of its own, is listed instead of its subtree (a nested
		// group: culled while its level is hidden). The bounds are not computed.
		std::optional<LODGroupComponent> BuildFromChildNames(Entity parent);

		// Gives `parent` the group of BuildFromChildNames and recalculates its bounds; does nothing when the
		// parent already has a LODGroup. Returns whether it added one.
		bool AddFromChildNames(Scene& scene, Entity parent);

	}

}
