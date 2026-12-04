#pragma once

#include "Melaphyre/Physics/ColliderGeometry.h"
#include "Melaphyre/Scene/Entity.h"

#include <cstdint>
#include <vector>

namespace Melaphyre {

	class Scene;

	// Collider outlines for the editor's debug-line pass (Docs/Design/Physics.md §17), grouped by how
	// the editor colours them. Drawn from component data and current world transforms, so they show
	// what the simulation uses in edit, play and simulate mode alike.
	struct ColliderWireframes
	{
		std::vector<WireLine> Solid;   // colliders and character controllers
		std::vector<WireLine> Trigger;
		std::vector<WireLine> Invalid; // colliders the simulation skips (zero scale, no radius)

		void Clear()
		{
			Solid.clear();
			Trigger.clear();
			Invalid.clear();
		}
	};

	// The colliders and character controller of one entity (not of its children). Mesh colliders need
	// an initialized PhysicsSystem with a mesh provider (convex ones show their cooked hull); without
	// mesh data they draw nothing.
	void AppendColliderWireframes(Entity entity, ColliderWireframes& out, uint32_t segments = DefaultWireframeSegments);
	// Every entity of the scene that is active in the hierarchy.
	void AppendSceneColliderWireframes(Scene& scene, ColliderWireframes& out, uint32_t segments = DefaultWireframeSegments);

}
