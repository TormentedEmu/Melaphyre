#pragma once

#include "Melaphyre/Asset/Mesh/MeshData.h"
#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace Melaphyre {

	// Tangent frames for normal mapping (Docs/Design/Assets.md §11.8).
	class TangentGenerator
	{
	public:
		// MikkTSpace tangents for a part (see MeshProcessing) from its positions, normals and the UV
		// set `uvSet` (0 or 1). MikkTSpace works per face corner: corners that share a vertex but get
		// different tangents (UV seams, mirrored UVs) split that vertex, so the vertex count may grow;
		// vertices without a split keep their index. glTF's v-down UVs are fed as (u, 1 - v), which
		// makes w = +1 for unmirrored UVs (bitangent = cross(normal, tangent) points to image up).
		static Result<void> GenerateMikkTSpace(MeshData& part, uint32_t uvSet = 0);

		// A tangent orthogonal to `normal` without UVs (Duff et al. 2017, "Building an Orthonormal
		// Basis, Revisited"), w = +1.
		static glm::vec4 TangentFromNormal(const glm::vec3& normal);
		// TangentFromNormal for every vertex of the part.
		static void GenerateFromNormals(MeshData& part);
	};

}
