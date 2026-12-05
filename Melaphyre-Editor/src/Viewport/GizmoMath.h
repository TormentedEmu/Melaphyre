#pragma once

#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Melaphyre {

	// One entity moved by the transform gizmo, captured when the drag starts.
	struct GizmoTarget
	{
		UUID Entity = 0;
		glm::mat4 StartWorld = glm::mat4(1.0f);
		glm::mat4 ParentWorld = glm::mat4(1.0f);
		glm::vec3 StartLocalScale = glm::vec3(1.0f);
	};

	struct GizmoLocalTransform
	{
		UUID Entity = 0;
		glm::vec3 Translation = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 Scale = glm::vec3(1.0f);
	};

	// What a gizmo handle changes. ImGuizmo's matrix carries position, rotation and axis lengths, and the
	// parts a handle does not change drift (incremental rotation shortens the axes by a few ulps), so only
	// the handle's own part is applied.
	enum class GizmoChange : uint8_t
	{
		Rigid = 0, // move and rotate handles: the frame's position and rotation
		Scale      // scale handles: the frame's axis lengths
	};

	// The transform gizmo's maths (Docs/Design/Editor.md §15.4), pure and unit-tested. The gizmo frame
	// starts with unit scale; ImGuizmo moves it from `gizmoStart` to `gizmoNow`. Every frame of a drag
	// works from the start state, so there is no drift and a cancelled drag returns exactly.
	namespace GizmoMath {

		// New local transforms of the targets (selection roots only):
		// - Rigid: D = rigid(gizmoNow) * inverse(rigid(gizmoStart)), world_i = D * StartWorld_i,
		//   local_i = inverse(ParentWorld_i) * world_i; the local scale stays StartLocalScale_i exactly;
		// - Scale: s = the axis lengths of gizmoNow over gizmoStart's, local scale = StartLocalScale_i * s;
		//   with `scaleAboutCenter` the positions also scale about the gizmo origin along the gizmo axes
		//   (Center pivot mode); the frame's position and rotation are not applied;
		// - the local rotation is read from local_i's axes with the signs of the local scale, so targets
		//   with mirrored (negative) scales keep their orientation.
		// Nullopt for degenerate matrices or non-finite results (nothing is submitted then).
		std::optional<std::vector<GizmoLocalTransform>> Apply(std::span<const GizmoTarget> targets, const glm::mat4& gizmoStart, const glm::mat4& gizmoNow, GizmoChange change, bool scaleAboutCenter);

		// The rotation of an entity's own axes in world space: its world matrix's axes divided by the signs
		// of its local scale (Math::DecomposeTransform folds a mirror into X, which would turn the Local
		// handles of a (1, -1, 1) scale around). Nullopt for degenerate matrices and for signs that do not
		// match the matrix's handedness (a mirrored parent).
		std::optional<glm::quat> GetAxesRotation(const glm::mat4& world, const glm::vec3& localScale);

		// The gizmo frame: at `position`, oriented by `rotation` (local space) or the world axes, unit scale.
		glm::mat4 MakeFrame(const glm::vec3& position, const glm::quat& rotation, bool local);

	}

}
