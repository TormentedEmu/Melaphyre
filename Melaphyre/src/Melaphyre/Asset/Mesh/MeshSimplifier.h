#pragma once

#include "Melaphyre/Asset/Mesh/MeshData.h"

#include <cstdint>

namespace Melaphyre {

	// Fewer triangles for the same shape (meshoptimizer, Docs/Design/AssetPipeline.md §10).
	class MeshSimplifier
	{
	public:
		// The mesh with about `targetTriangles` triangles, every submesh reduced in proportion. Vertices keep
		// their places and attributes, skin weights included, and submeshes their materials and order. The
		// result can have more triangles than asked for: shapes that cannot be reduced further (many separate
		// pieces, for instance) stay.
		static MeshData Simplify(const MeshData& mesh, uint32_t targetTriangles);
	};

}
