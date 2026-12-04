#pragma once

#include "Melaphyre/Asset/Mesh/MeshData.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Melaphyre {

	// Geometry operations used by the importers. A "part" is a MeshData holding one primitive: its
	// indices refer to its own vertices (0-based) and it has no submeshes yet; AppendPart() adds it to
	// a mesh as a new submesh.
	class MeshProcessing
	{
	public:
		// glTF triangle strips and fans as triangle lists (Docs/Design/Assets.md §11.5).
		static std::vector<uint32_t> TriangulateStrip(std::span<const uint32_t> indices);
		static std::vector<uint32_t> TriangulateFan(std::span<const uint32_t> indices);
		// Removes triangles that repeat a vertex index; returns how many were removed.
		static size_t RemoveDegenerateTriangles(std::vector<uint32_t>& indices);

		// Flat shading for parts without normals: every triangle gets its own three vertices with the
		// face normal (zero-area faces get +Y), then identical vertices are welded.
		static void GenerateFlatNormals(MeshData& part);
		// Replaces zero-length and non-finite normals by the area-weighted average of the adjacent face
		// normals (+Y when that is zero too) and renormalizes the rest. Returns the repaired count.
		static size_t RepairNormals(MeshData& part);
		// Merges vertices whose attributes are bitwise identical, keeping first-appearance order.
		static void WeldVertices(MeshData& part);
		// Drops vertices no triangle uses (glTF primitives often index a subset of a shared buffer).
		static void RemoveUnusedVertices(MeshData& part);

		// Appends a part as a new submesh; returns its index.
		static uint32_t AppendPart(MeshData& mesh, const MeshData& part, std::string name, AssetHandle defaultMaterial);
	};

}
