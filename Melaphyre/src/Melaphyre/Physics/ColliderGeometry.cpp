#include "mppch.h"
#include "ColliderGeometry.h"

#include "Melaphyre/Math/Math.h"

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		constexpr const char* ZeroScaleProblem = "the entity's world scale has a zero component";

		bool HasZeroComponent(const glm::vec3& scale)
		{
			return std::abs(scale.x) < MinColliderScale || std::abs(scale.y) < MinColliderScale || std::abs(scale.z) < MinColliderScale;
		}

		float MaxAbsComponent(const glm::vec3& value)
		{
			return std::max({ std::abs(value.x), std::abs(value.y), std::abs(value.z) });
		}

		EffectiveCollider Invalid(ColliderType type, const char* problem)
		{
			EffectiveCollider result;
			result.Type = type;
			result.Valid = false;
			result.Problem = problem;
			return result;
		}

		void AddCircle(const glm::vec3& center, const glm::vec3& axisA, const glm::vec3& axisB, float radius, uint32_t segments, const glm::vec3& position, const glm::quat& rotation, std::vector<WireLine>& out)
		{
			glm::vec3 previous = center + axisA * radius;
			for (uint32_t i = 1; i <= segments; i++)
			{
				const float angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
				const glm::vec3 current = center + (axisA * std::cos(angle) + axisB * std::sin(angle)) * radius;
				out.push_back({ position + rotation * previous, position + rotation * current });
				previous = current;
			}
		}

		// Half circle from +axisA through +axisB to -axisA.
		void AddHalfCircle(const glm::vec3& center, const glm::vec3& axisA, const glm::vec3& axisB, float radius, uint32_t segments, const glm::vec3& position, const glm::quat& rotation, std::vector<WireLine>& out)
		{
			glm::vec3 previous = center + axisA * radius;
			for (uint32_t i = 1; i <= segments; i++)
			{
				const float angle = glm::pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
				const glm::vec3 current = center + (axisA * std::cos(angle) + axisB * std::sin(angle)) * radius;
				out.push_back({ position + rotation * previous, position + rotation * current });
				previous = current;
			}
		}

		void AppendBox(const EffectiveCollider& box, const glm::vec3& position, const glm::quat& rotation, std::vector<WireLine>& out)
		{
			const glm::vec3& h = box.HalfExtents;
			std::array<glm::vec3, 8> corners;
			for (uint32_t i = 0; i < 8; i++)
			{
				const glm::vec3 local(i & 1u ? h.x : -h.x, i & 2u ? h.y : -h.y, i & 4u ? h.z : -h.z);
				corners[i] = position + rotation * (box.Center + local);
			}
			// Corners differ in one bit along each edge.
			constexpr std::array<std::pair<uint32_t, uint32_t>, 12> edges = { { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } } };
			for (const auto& [a, b] : edges)
				out.push_back({ corners[a], corners[b] });
		}

		void AppendCapsule(const EffectiveCollider& capsule, uint32_t segments, const glm::vec3& position, const glm::quat& rotation, std::vector<WireLine>& out)
		{
			const glm::vec3 x(1.0f, 0.0f, 0.0f), y(0.0f, 1.0f, 0.0f), z(0.0f, 0.0f, 1.0f);
			const float r = capsule.Radius;
			const glm::vec3 top = capsule.Center + y * capsule.HalfCylinderHeight;
			const glm::vec3 bottom = capsule.Center - y * capsule.HalfCylinderHeight;
			const uint32_t arcSegments = std::max(2u, segments / 2);

			AddCircle(top, x, z, r, segments, position, rotation, out);
			AddCircle(bottom, x, z, r, segments, position, rotation, out);
			AddHalfCircle(top, x, y, r, arcSegments, position, rotation, out);
			AddHalfCircle(top, z, y, r, arcSegments, position, rotation, out);
			AddHalfCircle(bottom, x, -y, r, arcSegments, position, rotation, out);
			AddHalfCircle(bottom, z, -y, r, arcSegments, position, rotation, out);
			for (const glm::vec3& side : { x, -x, z, -z })
				out.push_back({ position + rotation * (bottom + side * r), position + rotation * (top + side * r) });
		}

	}

	EffectiveCollider ComputeEffectiveCollider(const BoxColliderComponent& box, const glm::vec3& scale)
	{
		if (!Math::IsFinite(box.Size) || !Math::IsFinite(box.Center) || !Math::IsFinite(scale))
			return Invalid(ColliderType::Box, "the size, center or scale is not finite");

		EffectiveCollider result;
		result.Type = ColliderType::Box;
		glm::vec3 size = box.Size;
		if (size.x < 0.0f || size.y < 0.0f || size.z < 0.0f)
		{
			result.Problem = "a negative size was clamped to zero";
			size = glm::max(size, glm::vec3(0.0f));
		}
		// Zero extents are valid: a flat box (its convex radius becomes zero as well).
		result.HalfExtents = 0.5f * size * glm::abs(scale);
		const float minHalfExtent = std::min({ result.HalfExtents.x, result.HalfExtents.y, result.HalfExtents.z });
		// Jolt only clamps the radius to the smallest half extent, which rounds small boxes into
		// spheres; a fifth of the smallest extent keeps their corners.
		result.ConvexRadius = std::min(DefaultConvexRadius, 0.2f * minHalfExtent);
		result.Center = box.Center * scale;
		return result;
	}

	EffectiveCollider ComputeEffectiveCollider(const SphereColliderComponent& sphere, const glm::vec3& scale)
	{
		if (!std::isfinite(sphere.Radius) || !Math::IsFinite(sphere.Center) || !Math::IsFinite(scale))
			return Invalid(ColliderType::Sphere, "the radius, center or scale is not finite");
		if (HasZeroComponent(scale))
			return Invalid(ColliderType::Sphere, ZeroScaleProblem);

		EffectiveCollider result;
		result.Type = ColliderType::Sphere;
		result.Radius = sphere.Radius * MaxAbsComponent(scale);
		result.Center = sphere.Center * scale;
		if (!(result.Radius > 0.0f))
		{
			result.Valid = false;
			result.Problem = "the radius is not positive";
		}
		return result;
	}

	EffectiveCollider ComputeEffectiveCollider(const CapsuleColliderComponent& capsule, const glm::vec3& scale)
	{
		if (!std::isfinite(capsule.Radius) || !std::isfinite(capsule.Height) || !Math::IsFinite(capsule.Center) || !Math::IsFinite(scale))
			return Invalid(ColliderType::Capsule, "the radius, height, center or scale is not finite");
		if (HasZeroComponent(scale))
			return Invalid(ColliderType::Capsule, ZeroScaleProblem);

		EffectiveCollider result;
		result.Type = ColliderType::Capsule;
		result.Radius = capsule.Radius * std::max(std::abs(scale.x), std::abs(scale.z));
		const float height = std::max(0.0f, capsule.Height) * std::abs(scale.y);
		result.HalfCylinderHeight = std::max(0.0f, 0.5f * height - result.Radius);
		result.Center = capsule.Center * scale;
		if (!(result.Radius > 0.0f))
		{
			result.Valid = false;
			result.Problem = "the radius is not positive";
		}
		return result;
	}

	EffectiveCollider ComputeEffectiveCollider([[maybe_unused]] const MeshColliderComponent& mesh, const glm::vec3& scale)
	{
		if (!Math::IsFinite(scale))
			return Invalid(ColliderType::Mesh, "the scale is not finite");
		if (HasZeroComponent(scale))
			return Invalid(ColliderType::Mesh, ZeroScaleProblem);

		EffectiveCollider result;
		result.Type = ColliderType::Mesh;
		result.Scale = scale;
		return result;
	}

	EffectiveCollider ComputeEffectiveCharacter(const CharacterControllerComponent& controller, const glm::vec3& scale)
	{
		if (!std::isfinite(controller.Radius) || !std::isfinite(controller.Height) || !Math::IsFinite(controller.Center) || !Math::IsFinite(scale))
			return Invalid(ColliderType::Capsule, "the radius, height, center or scale is not finite");
		if (HasZeroComponent(scale))
			return Invalid(ColliderType::Capsule, ZeroScaleProblem);

		EffectiveCollider result;
		result.Type = ColliderType::Capsule;
		const glm::vec3 absoluteScale = glm::abs(scale);
		result.Radius = controller.Radius * std::max(absoluteScale.x, absoluteScale.z);
		const float height = std::max(0.0f, controller.Height) * absoluteScale.y;
		result.HalfCylinderHeight = std::max(0.0f, 0.5f * height - result.Radius);
		result.Center = controller.Center * absoluteScale;
		if (!(result.Radius > 0.0f))
		{
			result.Valid = false;
			result.Problem = "the radius is not positive";
		}
		return result;
	}

	void DecomposeColliderTransform(const glm::mat4& world, glm::vec3& position, glm::quat& rotation, glm::vec3& scale)
	{
		if (!Math::IsFinite(world))
		{
			position = glm::vec3(0.0f);
			rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			scale = glm::vec3(1.0f);
			return;
		}
		if (Math::DecomposeTransform(world, position, rotation, scale))
			return;

		// Degenerate: keep the translation and the lengths of the axes, and find a rotation from the
		// axes that are left.
		position = glm::vec3(world[3]);
		const std::array<glm::vec3, 3> axes = { glm::vec3(world[0]), glm::vec3(world[1]), glm::vec3(world[2]) };
		uint32_t zeroAxis = 3;
		uint32_t zeroCount = 0;
		for (uint32_t i = 0; i < 3; i++)
		{
			scale[i] = glm::length(axes[i]);
			if (scale[i] < MinColliderScale)
			{
				zeroAxis = i;
				zeroCount++;
			}
		}

		rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		if (zeroCount != 1)
			return;

		// Right-handed: axis z = cross(axis z+1, axis z+2) for z = 0, 1, 2.
		const uint32_t a = (zeroAxis + 1) % 3;
		const uint32_t b = (zeroAxis + 2) % 3;
		const glm::vec3 u = axes[a] / scale[a];
		glm::vec3 v = axes[b] - glm::dot(axes[b], u) * u;
		const float length = glm::length(v);
		if (length < MinColliderScale)
			return;
		v /= length;

		glm::mat3 basis;
		basis[a] = u;
		basis[b] = v;
		basis[zeroAxis] = glm::cross(u, v);
		rotation = glm::normalize(glm::quat_cast(basis));
	}

	std::vector<MeshEdge> BuildUniqueEdges(std::span<const uint32_t> triangleIndices, size_t vertexCount)
	{
		std::vector<MeshEdge> edges;
		edges.reserve(triangleIndices.size());
		for (size_t i = 0; i + 2 < triangleIndices.size(); i += 3)
		{
			const uint32_t triangle[3] = { triangleIndices[i], triangleIndices[i + 1], triangleIndices[i + 2] };
			if (triangle[0] >= vertexCount || triangle[1] >= vertexCount || triangle[2] >= vertexCount)
				continue;
			for (uint32_t corner = 0; corner < 3; corner++)
			{
				const uint32_t from = triangle[corner];
				const uint32_t to = triangle[(corner + 1) % 3];
				if (from != to)
					edges.emplace_back(std::min(from, to), std::max(from, to));
			}
		}
		std::sort(edges.begin(), edges.end());
		edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
		return edges;
	}

	void AppendWireframe(const EffectiveCollider& collider, const glm::vec3& position, const glm::quat& rotation, uint32_t segments, std::vector<WireLine>& out)
	{
		segments = std::max(segments, 4u);
		switch (collider.Type)
		{
			case ColliderType::Box:
				AppendBox(collider, position, rotation, out);
				break;
			case ColliderType::Sphere:
			{
				const glm::vec3 x(1.0f, 0.0f, 0.0f), y(0.0f, 1.0f, 0.0f), z(0.0f, 0.0f, 1.0f);
				AddCircle(collider.Center, x, y, collider.Radius, segments, position, rotation, out);
				AddCircle(collider.Center, y, z, collider.Radius, segments, position, rotation, out);
				AddCircle(collider.Center, z, x, collider.Radius, segments, position, rotation, out);
				break;
			}
			case ColliderType::Capsule:
				AppendCapsule(collider, segments, position, rotation, out);
				break;
			case ColliderType::Mesh:
				// Mesh wireframes need the mesh data: AppendMeshEdges.
				break;
		}
	}

	void AppendBoxCollider(const BoxColliderComponent& box, const glm::mat4& world, std::vector<WireLine>& out)
	{
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(world, position, rotation, scale);
		AppendWireframe(ComputeEffectiveCollider(box, scale), position, rotation, DefaultWireframeSegments, out);
	}

	void AppendSphereCollider(const SphereColliderComponent& sphere, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out)
	{
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(world, position, rotation, scale);
		AppendWireframe(ComputeEffectiveCollider(sphere, scale), position, rotation, segments, out);
	}

	void AppendCapsuleCollider(const CapsuleColliderComponent& capsule, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out)
	{
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(world, position, rotation, scale);
		AppendWireframe(ComputeEffectiveCollider(capsule, scale), position, rotation, segments, out);
	}

	void AppendCharacterController(const CharacterControllerComponent& controller, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out)
	{
		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(world, position, rotation, scale);
		// The character capsule stays upright whatever the entity's rotation.
		AppendWireframe(ComputeEffectiveCharacter(controller, scale), position, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), segments, out);
	}

	void AppendMeshEdges(std::span<const glm::vec3> positions, std::span<const MeshEdge> edges, const glm::mat4& world, std::vector<WireLine>& out)
	{
		out.reserve(out.size() + edges.size());
		for (const auto& [from, to] : edges)
		{
			if (from >= positions.size() || to >= positions.size())
				continue;
			out.push_back({ glm::vec3(world * glm::vec4(positions[from], 1.0f)), glm::vec3(world * glm::vec4(positions[to], 1.0f)) });
		}
	}

}
