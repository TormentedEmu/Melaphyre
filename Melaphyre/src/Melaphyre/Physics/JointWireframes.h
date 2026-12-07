#pragma once

#include "Melaphyre/Physics/ColliderGeometry.h"
#include "Melaphyre/Scene/Entity.h"

#include <vector>

namespace Melaphyre {

	class Scene;

	// Joint gizmos for the editor's collider overlay (Docs/Design/Joints.md §6), from component data and world
	// transforms: a cross at each anchor, the axis (hinge, slider, swing twist), a hinge's limit arc, and a line
	// to the connected anchor when it is somewhere else.
	struct JointWireframes
	{
		std::vector<WireLine> Lines;
		// Scratch for AppendSceneJointWireframes: keep one JointWireframes across frames and nothing is
		// allocated once both vectors have grown.
		std::vector<entt::entity> Entities;

		void Clear() { Lines.clear(); }
	};

	// The joints of one entity.
	void AppendJointWireframes(Entity entity, JointWireframes& out);
	// Every joint of the scene whose entity is active in the hierarchy.
	void AppendSceneJointWireframes(Scene& scene, JointWireframes& out);

}
