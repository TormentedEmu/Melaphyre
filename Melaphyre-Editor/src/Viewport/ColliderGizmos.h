#pragma once

#include "Melaphyre/Core/UUID.h"

#include <cstddef>
#include <span>

namespace Melaphyre {

	class DebugDrawList;
	class Scene;

	// The collider outlines of the selected entities in the Scene view: what Unity's collider gizmos show, so
	// a collider or a Character Controller can be sized against its model without turning on the outlines of
	// the whole scene (the "Collider outlines" toggle, which draws the same lines for every entity).
	namespace ColliderGizmos {

		// Lines of the colliders and character controllers of the selected entities and of everything below
		// them (a body's colliders are often on its children), each entity once however the selection nests,
		// in the colours of the scene-wide overlay (ColliderWireColors); entities that are not active in the
		// hierarchy draw nothing. Returns the number of lines added.
		size_t AddSelection(const Scene& scene, std::span<const UUID> selection, DebugDrawList& lines);

	}

}
