#include "GizmoMath.h"

#include "Melaphyre/Math/Math.h"

#include <glm/gtc/matrix_transform.hpp>

#include <optional>
#include <vector>

namespace Melaphyre::GizmoMath {

	namespace {

		// The rotation of a local basis whose axes carry the given signed scales. Math::DecomposeTransform
		// would move any reflection into X instead, which turns a (1, -1, 1) scale into a 180 degree turn
		// about Z once the signed scale is applied again. Each axis is divided by its scale's sign, then
		// Gram-Schmidt removes shear (from non-uniformly scaled parents) and drift. Nullopt when an axis is
		// degenerate or the signs do not match the basis' handedness.
		std::optional<glm::quat> RotationOfSignedBasis(const glm::mat3& basis, const glm::vec3& signedScale)
		{
			glm::vec3 axes[3];
			for (int i = 0; i < 3; i++)
			{
				const float length = glm::length(basis[i]);
				if (!(length > Math::Epsilon))
					return std::nullopt;
				axes[i] = basis[i] / (signedScale[i] < 0.0f ? -length : length);
			}
			if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 1e-4f)
				return std::nullopt;
			const glm::vec3 orthogonalY = axes[1] - glm::dot(axes[1], axes[0]) * axes[0];
			if (glm::length(orthogonalY) < Math::Epsilon)
				return std::nullopt;
			axes[1] = glm::normalize(orthogonalY);
			axes[2] = glm::cross(axes[0], axes[1]);
			return glm::normalize(glm::quat_cast(glm::mat3(axes[0], axes[1], axes[2])));
		}

	}

	std::optional<std::vector<GizmoLocalTransform>> Apply(std::span<const GizmoTarget> targets, const glm::mat4& gizmoStart, const glm::mat4& gizmoNow, GizmoChange change, bool scaleAboutCenter)
	{
		glm::vec3 startPosition(0.0f);
		glm::quat startRotation(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 startScale(1.0f);
		glm::vec3 nowPosition(0.0f);
		glm::quat nowRotation(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 nowScale(1.0f);
		if (!Math::DecomposeTransform(gizmoStart, startPosition, startRotation, startScale) || !Math::DecomposeTransform(gizmoNow, nowPosition, nowRotation, nowScale))
			return std::nullopt;
		// The frame starts with unit scale; ratios keep it exact when it does not.
		const glm::vec3 scale = change == GizmoChange::Scale ? nowScale / startScale : glm::vec3(1.0f);
		if (!Math::IsFinite(scale))
			return std::nullopt;

		// Move and rotate handles carry the frame's rigid motion; scale handles leave the frame in place.
		glm::mat4 delta(1.0f);
		if (change == GizmoChange::Rigid)
		{
			const glm::mat4 rigidStart = Math::ComposeTransform(startPosition, startRotation, glm::vec3(1.0f));
			const glm::mat4 rigidNow = Math::ComposeTransform(nowPosition, nowRotation, glm::vec3(1.0f));
			delta = rigidNow * glm::inverse(rigidStart);
		}

		std::vector<GizmoLocalTransform> results;
		results.reserve(targets.size());
		for (const GizmoTarget& target : targets)
		{
			glm::mat4 world = delta * target.StartWorld;
			if (change == GizmoChange::Scale && scaleAboutCenter)
			{
				// The position scales about the gizmo origin along the gizmo axes.
				const glm::vec3 position = glm::vec3(world[3]);
				const glm::vec3 offset = glm::inverse(startRotation) * (position - startPosition);
				world[3] = glm::vec4(startPosition + startRotation * (offset * scale), 1.0f);
			}
			const glm::mat4 local = glm::inverse(target.ParentWorld) * world;
			if (!Math::IsFinite(local))
				return std::nullopt;
			GizmoLocalTransform result;
			result.Entity = target.Entity;
			result.Translation = glm::vec3(local[3]);
			// The scale is the start scale (times the gizmo's for scale handles): decomposing would add drift
			// and lose the signs of mirrored scales. The rotation is the one that goes with those signs.
			result.Scale = target.StartLocalScale * scale;
			const std::optional<glm::quat> rotation = RotationOfSignedBasis(glm::mat3(local), target.StartLocalScale);
			if (!rotation)
				return std::nullopt;
			result.Rotation = *rotation;
			if (!Math::IsFinite(result.Translation) || !Math::IsFinite(result.Rotation) || !Math::IsFinite(result.Scale))
				return std::nullopt;
			results.push_back(result);
		}
		return results;
	}

	std::optional<glm::quat> GetAxesRotation(const glm::mat4& world, const glm::vec3& localScale)
	{
		return RotationOfSignedBasis(glm::mat3(world), localScale);
	}

	glm::mat4 MakeFrame(const glm::vec3& position, const glm::quat& rotation, bool local)
	{
		return Math::ComposeTransform(position, local ? glm::normalize(rotation) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
	}

}
