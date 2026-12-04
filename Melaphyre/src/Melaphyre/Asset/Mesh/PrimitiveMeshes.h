#pragma once

#include "Melaphyre/Asset/Mesh/MeshData.h"

namespace Melaphyre {

	// The built-in primitive meshes (Docs/Design/Assets.md §13): unit-scale like Unity, centred at the
	// origin, counter-clockwise front faces seen from outside, unit normals, analytic tangents with
	// w = +1 (MikkTSpace-compatible), UV (0,0) at the top-left of the image seen from outside, UV1 =
	// UV0, white vertex colours, one submesh. Generated with double-precision trigonometry rounded to
	// float, so the data is identical on every compiler.
	class PrimitiveMeshes
	{
	public:
		static MeshData CreateCube();     // size 1: 24 vertices, 36 indices
		static MeshData CreateSphere();   // radius 0.5, 32 segments, 16 rings: 559 vertices, 2880 indices
		static MeshData CreatePlane();    // 10 x 10 in XZ facing +Y, 10 x 10 cells: 121 vertices, 600 indices
		static MeshData CreateQuad();     // 1 x 1 in XY facing +Z: 4 vertices, 6 indices
		static MeshData CreateCylinder(); // radius 0.5, height 2, capped: 132 vertices, 384 indices
		static MeshData CreateCapsule();  // radius 0.5, height 2: 592 vertices, 3072 indices
		static MeshData CreateCone();     // base radius 0.5, height 1: 98 vertices, 192 indices
		static MeshData CreateTorus();    // major radius 0.375, minor 0.125: 561 vertices, 3072 indices
	};

}
