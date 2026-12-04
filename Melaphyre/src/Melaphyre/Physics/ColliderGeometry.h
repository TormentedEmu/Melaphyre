#pragma once

#include "Melaphyre/Scene/Components.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// Collider dimensions as the simulation sees them, and wireframes drawn from the same numbers
// (Docs/Design/Physics.md §7.3, §17). Pure math: no Jolt, usable by the editor in edit mode.

namespace Melaphyre {

	// Scale components smaller than this make a collider degenerate (boxes become flat, every other
	// collider is skipped). Jolt would silently replace them with 1e-6.
	inline constexpr float MinColliderScale = 1e-6f;
	// Jolt's default convex radius (JPH::cDefaultConvexRadius).
	inline constexpr float DefaultConvexRadius = 0.05f;
	// Segments of the circles in sphere, capsule and character wireframes.
	inline constexpr uint32_t DefaultWireframeSegments = 24;

	enum class ColliderType : uint8_t
	{
		Box = 0,
		Sphere,
		Capsule,
		Mesh
	};

	// A collider with the entity's world scale baked in, in the entity's unscaled local frame (world
	// position and rotation, no scale).
	struct EffectiveCollider
	{
		ColliderType Type = ColliderType::Box;
		// False: the collider is skipped (zero scale, no radius). Problem names the reason.
		bool Valid = true;
		// Set when the collider is valid but its input was adjusted (negative box size), or when invalid.
		const char* Problem = nullptr;
		glm::vec3 Center = glm::vec3(0.0f);      // Center ⊙ scale (signed: mirroring moves it)
		glm::vec3 HalfExtents = glm::vec3(0.0f); // Box
		float ConvexRadius = 0.0f;               // Box
		float Radius = 0.0f;                     // Sphere, Capsule
		float HalfCylinderHeight = 0.0f;         // Capsule: half the straight part; 0 makes a sphere
		glm::vec3 Scale = glm::vec3(1.0f);       // Mesh: the scale applied to the mesh
	};

	// Unity's scale rules: box half extents 0.5·Size·|S|; sphere radius Radius·max|S|; capsule radius
	// Radius·max(|S.x|, |S.z|), total height Height·|S.y| along local Y.
	EffectiveCollider ComputeEffectiveCollider(const BoxColliderComponent& box, const glm::vec3& scale);
	EffectiveCollider ComputeEffectiveCollider(const SphereColliderComponent& sphere, const glm::vec3& scale);
	EffectiveCollider ComputeEffectiveCollider(const CapsuleColliderComponent& capsule, const glm::vec3& scale);
	EffectiveCollider ComputeEffectiveCollider(const MeshColliderComponent& mesh, const glm::vec3& scale);
	// The character's upright capsule (never rotated with the entity); Center ⊙ |scale|.
	EffectiveCollider ComputeEffectiveCharacter(const CharacterControllerComponent& controller, const glm::vec3& scale);

	// Splits a world matrix into position, rotation and scale like Math::DecomposeTransform, but never
	// fails: zero scale components keep a valid rotation (rebuilt from the other axes, identity when
	// two or more axes vanish) and non-finite input gives the identity.
	void DecomposeColliderTransform(const glm::mat4& world, glm::vec3& position, glm::quat& rotation, glm::vec3& scale);

	struct WireLine
	{
		glm::vec3 Start = glm::vec3(0.0f);
		glm::vec3 End = glm::vec3(0.0f);
	};

	using MeshEdge = std::pair<uint32_t, uint32_t>;

	// Each shared triangle edge once (smaller index first, sorted); out-of-range indices are skipped.
	std::vector<MeshEdge> BuildUniqueEdges(std::span<const uint32_t> triangleIndices, size_t vertexCount);

	// Lines of an effective collider placed at `position`/`rotation` (the entity's unscaled frame).
	// Box: 12 lines. Sphere: 3 circles of `segments` lines. Capsule: 2 rings of `segments` lines,
	// 4 half circles of segments/2 lines and 4 side lines.
	void AppendWireframe(const EffectiveCollider& collider, const glm::vec3& position, const glm::quat& rotation, uint32_t segments, std::vector<WireLine>& out);

	// Component-level helpers: the collider of an entity with world matrix `world`.
	void AppendBoxCollider(const BoxColliderComponent& box, const glm::mat4& world, std::vector<WireLine>& out);
	void AppendSphereCollider(const SphereColliderComponent& sphere, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out);
	void AppendCapsuleCollider(const CapsuleColliderComponent& capsule, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out);
	void AppendCharacterController(const CharacterControllerComponent& controller, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out);
	// Mesh-space positions and edges transformed by the entity's world matrix (scale included).
	void AppendMeshEdges(std::span<const glm::vec3> positions, std::span<const MeshEdge> edges, const glm::mat4& world, std::vector<WireLine>& out);

}
