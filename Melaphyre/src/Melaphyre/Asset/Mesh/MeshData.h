#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Math/Geometry.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Melaphyre {

	// A range of a mesh drawn with one material.
	struct Submesh
	{
		uint32_t IndexOffset = 0; // into MeshData::Indices
		uint32_t IndexCount = 0;  // a multiple of 3; 0 for a primitive that failed to import
		uint32_t BaseVertex = 0;  // indices are relative to BaseVertex
		uint32_t VertexCount = 0;
		AABB Bounds;
		AssetHandle DefaultMaterial = 0; // the material the source file assigns (0 = default material)
		std::string Name;
	};

	// The engine's CPU mesh: triangles only, structure of arrays. Every attribute array has one entry
	// per vertex (attributes missing in the source are filled with defaults), so every mesh has the
	// same GPU vertex layout:
	//   stream 0: float3 position
	//   stream 1: float3 normal, float4 tangent, float2 uv0, float2 uv1, half4 colour
	// Conventions (glTF's): right-handed, +Y up, counter-clockwise front faces, UV (0,0) = top-left
	// of the image. Kept after the GPU upload for physics (mesh colliders) and picking.
	//
	// Skinned meshes (Docs/Design/Animation.md §2.1) also have four joint influences per vertex:
	// joint indices into the skeleton the mesh is rendered with and their weights (each in [0, 1],
	// summing to 1). Positions, normals and tangents are the bind pose.
	struct MeshData
	{
		std::vector<glm::vec3> Positions;
		std::vector<glm::vec3> Normals;  // unit length
		std::vector<glm::vec4> Tangents; // xyz unit, w = +-1: bitangent = cross(normal, tangent.xyz) * w
		std::vector<glm::vec2> UV0;
		std::vector<glm::vec2> UV1;   // a copy of UV0 when the source has no second set
		std::vector<glm::vec4> Colors; // linear RGBA multiplier, default (1, 1, 1, 1)
		std::vector<glm::u16vec4> Joints; // skinned meshes only (else empty): one per vertex
		std::vector<glm::vec4> Weights;   // skinned meshes only: the weights of Joints
		// Skinned meshes only: per joint index, the bounds of the bind-pose positions of the vertices the
		// joint influences (invalid for joints that influence none). Its size is the joint count the mesh
		// needs: the highest joint index used + 1.
		std::vector<AABB> JointBounds;
		std::vector<uint32_t> Indices; // per submesh, relative to its BaseVertex
		std::vector<Submesh> Submeshes;
		AABB Bounds;

		uint32_t GetVertexCount() const { return static_cast<uint32_t>(Positions.size()); }
		uint32_t GetIndexCount() const { return static_cast<uint32_t>(Indices.size()); }
		uint32_t GetTriangleCount() const { return static_cast<uint32_t>(Indices.size() / 3); }
		bool IsSkinned() const { return !Joints.empty(); }
		// The number of skeleton joints the mesh's vertices refer to (0 for unskinned meshes).
		uint32_t GetJointCount() const { return static_cast<uint32_t>(JointBounds.size()); }
		// Whether 16-bit indices suffice (every submesh has at most 65536 vertices).
		bool CanUse16BitIndices() const;

		// Fills missing attribute arrays with defaults (UV1 = UV0) so every array has one entry per
		// vertex. A skinned mesh's vertices without influences are bound to joint 0.
		void FillMissingAttributes();
		// Recomputes every submesh's bounds and the mesh bounds from the positions.
		void ComputeBounds();
		// Recomputes JointBounds from the positions, joints and weights (skinned meshes only).
		void ComputeJointBounds();
		// Checks the invariants above (array sizes, index ranges, submesh ranges, skin weights and joint
		// bounds); the message names the first violation.
		Result<void> Validate() const;
	};

}
