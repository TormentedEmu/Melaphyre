#include <doctest/doctest.h>

#include "Melaphyre/Asset/Mesh/MeshProcessing.h"
#include "Melaphyre/Asset/Mesh/MeshSimplifier.h"
#include "Melaphyre/Asset/Mesh/PrimitiveMeshes.h"
#include "Melaphyre/Asset/Mesh/TangentGenerator.h"

#include <glm/glm.hpp>

#include <cmath>
#include <functional>
#include <string>
#include <vector>

using namespace Melaphyre;

namespace {

	struct PrimitiveCase
	{
		const char* Name;
		std::function<MeshData()> Create;
		uint32_t Vertices;
		uint32_t Indices;
		glm::vec3 Min;
		glm::vec3 Max;
	};

	std::vector<PrimitiveCase> GetPrimitiveCases()
	{
		return {
			{ "Cube", &PrimitiveMeshes::CreateCube, 24, 36, glm::vec3(-0.5f), glm::vec3(0.5f) },
			{ "Sphere", &PrimitiveMeshes::CreateSphere, 559, 2880, glm::vec3(-0.5f), glm::vec3(0.5f) },
			{ "Plane", &PrimitiveMeshes::CreatePlane, 121, 600, glm::vec3(-5.0f, 0.0f, -5.0f), glm::vec3(5.0f, 0.0f, 5.0f) },
			{ "Quad", &PrimitiveMeshes::CreateQuad, 4, 6, glm::vec3(-0.5f, -0.5f, 0.0f), glm::vec3(0.5f, 0.5f, 0.0f) },
			{ "Cylinder", &PrimitiveMeshes::CreateCylinder, 132, 384, glm::vec3(-0.5f, -1.0f, -0.5f), glm::vec3(0.5f, 1.0f, 0.5f) },
			{ "Capsule", &PrimitiveMeshes::CreateCapsule, 592, 3072, glm::vec3(-0.5f, -1.0f, -0.5f), glm::vec3(0.5f, 1.0f, 0.5f) },
			{ "Cone", &PrimitiveMeshes::CreateCone, 98, 192, glm::vec3(-0.5f), glm::vec3(0.5f) },
			{ "Torus", &PrimitiveMeshes::CreateTorus, 561, 3072, glm::vec3(-0.5f, -0.125f, -0.5f), glm::vec3(0.5f, 0.125f, 0.5f) },
		};
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-5f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance)));
	}

	// A part with one quad per entry of `us` (left to right): vertices at x = 0, 1, 2, ... with the
	// given u per column, v = 1 at the bottom and 0 at the top, facing +Z.
	MeshData MakeStrip(const std::vector<float>& us)
	{
		MeshData part;
		const uint32_t columns = static_cast<uint32_t>(us.size());
		for (uint32_t row = 0; row < 2; row++)
		{
			for (uint32_t column = 0; column < columns; column++)
			{
				part.Positions.push_back(glm::vec3(static_cast<float>(column), static_cast<float>(row), 0.0f));
				part.Normals.push_back(glm::vec3(0.0f, 0.0f, 1.0f));
				part.UV0.push_back(glm::vec2(us[column], row == 0 ? 1.0f : 0.0f));
			}
		}
		for (uint32_t column = 0; column + 1 < columns; column++)
		{
			const uint32_t bottomLeft = column;
			const uint32_t bottomRight = column + 1;
			const uint32_t topLeft = columns + column;
			const uint32_t topRight = columns + column + 1;
			part.Indices.insert(part.Indices.end(), { bottomLeft, bottomRight, topRight, bottomLeft, topRight, topLeft });
		}
		part.FillMissingAttributes();
		return part;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("PrimitiveMeshes: counts, bounds and attribute invariants")
	{
		for (const PrimitiveCase& primitive : GetPrimitiveCases())
		{
			CAPTURE(primitive.Name);
			const MeshData mesh = primitive.Create();
			CHECK(mesh.Validate().IsOk());
			CHECK(mesh.GetVertexCount() == primitive.Vertices);
			CHECK(mesh.GetIndexCount() == primitive.Indices);
			REQUIRE(mesh.Submeshes.size() == 1);
			CHECK(mesh.Submeshes[0].IndexCount == primitive.Indices);
			CHECK(mesh.CanUse16BitIndices());
			CHECK(Near(mesh.Bounds.Min, primitive.Min));
			CHECK(Near(mesh.Bounds.Max, primitive.Max));

			bool unitNormals = true;
			bool unitTangents = true;
			bool orthogonal = true;
			bool rightHanded = true;
			bool uvInRange = true;
			for (uint32_t v = 0; v < mesh.GetVertexCount(); v++)
			{
				unitNormals = unitNormals && std::abs(glm::length(mesh.Normals[v]) - 1.0f) < 1e-5f;
				unitTangents = unitTangents && std::abs(glm::length(glm::vec3(mesh.Tangents[v])) - 1.0f) < 1e-5f;
				orthogonal = orthogonal && std::abs(glm::dot(mesh.Normals[v], glm::vec3(mesh.Tangents[v]))) < 1e-5f;
				rightHanded = rightHanded && mesh.Tangents[v].w == 1.0f;
				uvInRange = uvInRange && mesh.UV0[v].x >= 0.0f && mesh.UV0[v].x <= 1.0f && mesh.UV0[v].y >= 0.0f && mesh.UV0[v].y <= 1.0f;
				CHECK(mesh.UV1[v] == mesh.UV0[v]);
				CHECK(mesh.Colors[v] == glm::vec4(1.0f));
			}
			CHECK(unitNormals);
			CHECK(unitTangents);
			CHECK(orthogonal);
			CHECK(rightHanded);
			CHECK(uvInRange);
		}
	}

	TEST_CASE("PrimitiveMeshes: counter-clockwise from outside, UVs not mirrored, no degenerate triangles")
	{
		for (const PrimitiveCase& primitive : GetPrimitiveCases())
		{
			CAPTURE(primitive.Name);
			const MeshData mesh = primitive.Create();
			size_t wrongWinding = 0;
			size_t degenerate = 0;
			size_t wrongTangent = 0;
			size_t wrongBitangent = 0;
			for (uint32_t t = 0; t < mesh.GetTriangleCount(); t++)
			{
				const uint32_t a = mesh.Indices[t * 3];
				const uint32_t b = mesh.Indices[t * 3 + 1];
				const uint32_t c = mesh.Indices[t * 3 + 2];
				const glm::vec3 e1 = mesh.Positions[b] - mesh.Positions[a];
				const glm::vec3 e2 = mesh.Positions[c] - mesh.Positions[a];
				const glm::vec3 faceNormal = glm::cross(e1, e2);
				if (glm::length(faceNormal) < 1e-9f)
				{
					degenerate++;
					continue;
				}
				const glm::vec3 averageNormal = mesh.Normals[a] + mesh.Normals[b] + mesh.Normals[c];
				if (glm::dot(faceNormal, averageNormal) <= 0.0f)
					wrongWinding++;

				// The UV-derived frame: dP/du must follow the tangent and -dP/dv (image up) the
				// bitangent cross(N, T) * w.
				const glm::vec2 d1 = mesh.UV0[b] - mesh.UV0[a];
				const glm::vec2 d2 = mesh.UV0[c] - mesh.UV0[a];
				const float determinant = d1.x * d2.y - d2.x * d1.y;
				if (std::abs(determinant) < 1e-12f)
					continue;
				const glm::vec3 dPdu = (e1 * d2.y - e2 * d1.y) / determinant;
				const glm::vec3 dPdv = (e2 * d1.x - e1 * d2.x) / determinant;
				const glm::vec3 tangent = glm::vec3(mesh.Tangents[a] + mesh.Tangents[b] + mesh.Tangents[c]);
				const glm::vec3 bitangent = glm::cross(averageNormal, tangent);
				if (glm::dot(dPdu, tangent) <= 0.0f)
					wrongTangent++;
				if (glm::dot(-dPdv, bitangent) <= 0.0f)
					wrongBitangent++;
			}
			CHECK(degenerate == 0);
			CHECK(wrongWinding == 0);
			CHECK(wrongTangent == 0);
			CHECK(wrongBitangent == 0);
		}
	}

	TEST_CASE("PrimitiveMeshes: generation is deterministic")
	{
		const MeshData first = PrimitiveMeshes::CreateTorus();
		const MeshData second = PrimitiveMeshes::CreateTorus();
		CHECK(first.Positions == second.Positions);
		CHECK(first.Indices == second.Indices);
		// The seam vertices are bitwise copies of the first column.
		const MeshData sphere = PrimitiveMeshes::CreateSphere();
		CHECK(sphere.Positions[32] == sphere.Positions[64]);
	}

	TEST_CASE("TangentGenerator: MikkTSpace reproduces the analytic tangents of flat primitives")
	{
		for (auto create : { &PrimitiveMeshes::CreateCube, &PrimitiveMeshes::CreatePlane, &PrimitiveMeshes::CreateQuad })
		{
			MeshData part = create();
			const uint32_t vertexCount = part.GetVertexCount();
			std::vector<glm::vec4> expected;
			for (uint32_t index : part.Indices)
				expected.push_back(part.Tangents[index]);
			part.Submeshes.clear();

			REQUIRE(TangentGenerator::GenerateMikkTSpace(part).IsOk());
			CHECK(part.GetVertexCount() == vertexCount); // no seams to split
			for (size_t corner = 0; corner < part.Indices.size(); corner++)
			{
				const glm::vec4 tangent = part.Tangents[part.Indices[corner]];
				CHECK(Near(glm::vec3(tangent), glm::vec3(expected[corner]), 1e-4f));
				CHECK(tangent.w == expected[corner].w);
			}
		}
	}

	TEST_CASE("TangentGenerator: glTF UVs give w = +1, mirrored UVs w = -1, mirror seams split vertices")
	{
		MeshData plain = MakeStrip({ 0.0f, 1.0f });
		REQUIRE(TangentGenerator::GenerateMikkTSpace(plain).IsOk());
		CHECK(Near(glm::vec3(plain.Tangents[0]), glm::vec3(1.0f, 0.0f, 0.0f)));
		CHECK(plain.Tangents[0].w == 1.0f);

		MeshData mirrored = MakeStrip({ 1.0f, 0.0f });
		REQUIRE(TangentGenerator::GenerateMikkTSpace(mirrored).IsOk());
		CHECK(Near(glm::vec3(mirrored.Tangents[0]), glm::vec3(-1.0f, 0.0f, 0.0f)));
		CHECK(mirrored.Tangents[0].w == -1.0f);

		// Two quads mirrored at x = 1: the shared column gets two tangent frames.
		MeshData seam = MakeStrip({ 0.0f, 1.0f, 0.0f });
		REQUIRE(seam.GetVertexCount() == 6);
		REQUIRE(TangentGenerator::GenerateMikkTSpace(seam).IsOk());
		CHECK(seam.GetVertexCount() == 8);
		CHECK(seam.Validate().IsOk());
		size_t negative = 0;
		for (const glm::vec4& tangent : seam.Tangents)
			negative += tangent.w < 0.0f ? 1 : 0;
		CHECK(negative == 4);

		for (const glm::vec3& normal : { glm::vec3(0, 0, 1), glm::vec3(0, 0, -1), glm::vec3(0, 1, 0), glm::normalize(glm::vec3(1, 2, 3)) })
		{
			const glm::vec4 tangent = TangentGenerator::TangentFromNormal(normal);
			CHECK(std::abs(glm::dot(glm::vec3(tangent), normal)) < 1e-5f);
			CHECK(std::abs(glm::length(glm::vec3(tangent)) - 1.0f) < 1e-5f);
			CHECK(tangent.w == 1.0f);
		}
	}

	TEST_CASE("MeshProcessing: strips, fans and degenerate triangles")
	{
		const std::vector<uint32_t> five = { 0, 1, 2, 3, 4 };
		CHECK(MeshProcessing::TriangulateStrip(five) == std::vector<uint32_t>{ 0, 1, 2, 1, 3, 2, 2, 3, 4 });
		CHECK(MeshProcessing::TriangulateFan(five) == std::vector<uint32_t>{ 1, 2, 0, 2, 3, 0, 3, 4, 0 });
		CHECK(MeshProcessing::TriangulateStrip(std::vector<uint32_t>{ 0, 1 }).empty());

		std::vector<uint32_t> indices = { 0, 1, 2, 3, 3, 4, 5, 6, 5, 7, 8, 9 };
		CHECK(MeshProcessing::RemoveDegenerateTriangles(indices) == 2);
		CHECK(indices == std::vector<uint32_t>{ 0, 1, 2, 7, 8, 9 });
	}

	TEST_CASE("MeshProcessing: flat normals, normal repair, welding and unused vertices")
	{
		MeshData folded;
		folded.Positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };
		folded.Indices = { 0, 1, 2, 0, 3, 1 };
		MeshProcessing::GenerateFlatNormals(folded);
		CHECK(folded.GetVertexCount() == 6);
		CHECK(Near(folded.Normals[folded.Indices[0]], glm::vec3(0, 1, 0)));
		CHECK(Near(folded.Normals[folded.Indices[3]], glm::vec3(0, 0, -1)));

		MeshData broken = MakeStrip({ 0.0f, 1.0f });
		broken.Normals[1] = glm::vec3(0.0f);
		broken.Normals[2] = glm::vec3(std::nanf(""), 0.0f, 0.0f);
		broken.Normals[3] = glm::vec3(0.0f, 0.0f, 3.0f);
		CHECK(MeshProcessing::RepairNormals(broken) == 2);
		CHECK(Near(broken.Normals[1], glm::vec3(0, 0, 1)));
		CHECK(Near(broken.Normals[2], glm::vec3(0, 0, 1)));
		CHECK(Near(broken.Normals[3], glm::vec3(0, 0, 1)));

		MeshData duplicated = MakeStrip({ 0.0f, 1.0f });
		duplicated.Positions.push_back(duplicated.Positions[0]);
		duplicated.Normals.push_back(duplicated.Normals[0]);
		duplicated.UV0.push_back(duplicated.UV0[0]);
		duplicated.FillMissingAttributes();
		duplicated.Tangents[4] = duplicated.Tangents[0];
		duplicated.UV1[4] = duplicated.UV1[0];
		duplicated.Indices.push_back(4);
		duplicated.Indices.push_back(1);
		duplicated.Indices.push_back(3);
		MeshProcessing::WeldVertices(duplicated);
		CHECK(duplicated.GetVertexCount() == 4);
		CHECK(duplicated.Indices[6] == 0);

		MeshData sparse = MakeStrip({ 0.0f, 1.0f, 0.0f });
		sparse.Indices = { 3, 5, 4 };
		MeshProcessing::RemoveUnusedVertices(sparse);
		CHECK(sparse.GetVertexCount() == 3);
		CHECK(sparse.Indices == std::vector<uint32_t>{ 0, 2, 1 });
		CHECK(sparse.Positions[0] == glm::vec3(0, 1, 0));
	}

	TEST_CASE("MeshData: AppendPart, bounds and validation errors")
	{
		MeshData mesh;
		MeshProcessing::AppendPart(mesh, PrimitiveMeshes::CreateQuad(), "A", 0);
		MeshData moved = PrimitiveMeshes::CreateQuad();
		for (glm::vec3& position : moved.Positions)
			position.x += 10.0f;
		moved.Submeshes.clear();
		MeshProcessing::AppendPart(mesh, moved, "B", 7777);
		REQUIRE(mesh.Submeshes.size() == 2);
		CHECK(mesh.Submeshes[1].BaseVertex == 4);
		CHECK(mesh.Submeshes[1].IndexOffset == 6);
		CHECK(mesh.Submeshes[1].DefaultMaterial == AssetHandle(7777));
		CHECK(mesh.Bounds.Max.x == doctest::Approx(10.5f));
		CHECK(mesh.Validate().IsOk());

		MeshData invalid = mesh;
		invalid.Indices[7] = 100;
		CHECK(invalid.Validate().IsError());
		invalid = mesh;
		invalid.Normals.pop_back();
		CHECK(invalid.Validate().IsError());
	}

	TEST_CASE("MeshSimplifier: fewer triangles, the same shape, submeshes and attributes")
	{
		const MeshData sphere = PrimitiveMeshes::CreateSphere();
		const MeshData torus = PrimitiveMeshes::CreateTorus();
		MeshData mesh;
		MeshProcessing::AppendPart(mesh, sphere, "Sphere", 11);
		MeshProcessing::AppendPart(mesh, torus, "Torus", 12);
		MeshProcessing::AppendPart(mesh, MeshData(), "Failed", 13);
		mesh.ComputeBounds();
		const uint32_t triangles = mesh.GetTriangleCount();

		const MeshData half = MeshSimplifier::Simplify(mesh, triangles / 2);
		CHECK(half.Validate().IsOk());
		CHECK(half.GetTriangleCount() <= triangles / 2);
		CHECK(half.GetTriangleCount() > triangles / 3);
		CHECK(half.GetVertexCount() < mesh.GetVertexCount());
		CHECK(Near(half.Bounds.Min, mesh.Bounds.Min, 0.05f));
		CHECK(Near(half.Bounds.Max, mesh.Bounds.Max, 0.05f));
		REQUIRE(half.Submeshes.size() == 3);
		for (size_t s = 0; s < 3; s++)
		{
			CAPTURE(s);
			CHECK(half.Submeshes[s].Name == mesh.Submeshes[s].Name);
			CHECK(half.Submeshes[s].DefaultMaterial == mesh.Submeshes[s].DefaultMaterial);
			// Each one gives up its share.
			CHECK(half.Submeshes[s].IndexCount <= mesh.Submeshes[s].IndexCount / 2 + 3);
		}
		// Every vertex left is one of the sphere's: on its surface, with its normal.
		for (uint32_t v = 0; v < half.Submeshes[0].VertexCount; v++)
			CHECK(Near(half.Normals[v], glm::normalize(half.Positions[v]), 1e-3f));

		// The same input gives the same output; enough triangles change nothing.
		CHECK(MeshSimplifier::Simplify(mesh, triangles / 2).Indices == half.Indices);
		CHECK(MeshSimplifier::Simplify(mesh, triangles).Indices == mesh.Indices);
		CHECK(MeshSimplifier::Simplify(MeshData(), 10).Indices.empty());
		// No shape disappears however few are asked for.
		const MeshData least = MeshSimplifier::Simplify(mesh, 1);
		CHECK(least.Validate().IsOk());
		CHECK(least.Submeshes[0].IndexCount >= 3);
		CHECK(least.Submeshes[1].IndexCount >= 3);
	}

	TEST_CASE("MeshSimplifier: skinned meshes keep their vertices' joints and weights")
	{
		MeshData part = PrimitiveMeshes::CreateCapsule();
		for (const glm::vec3& position : part.Positions)
		{
			part.Joints.push_back(glm::u16vec4(position.y > 0.0f ? 1 : 0, 0, 0, 0));
			part.Weights.push_back(glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
		}
		MeshData mesh;
		MeshProcessing::AppendPart(mesh, part, "Body", 0);
		mesh.ComputeJointBounds();

		const MeshData reduced = MeshSimplifier::Simplify(mesh, mesh.GetTriangleCount() / 4);
		CHECK(reduced.Validate().IsOk());
		CHECK(reduced.GetTriangleCount() <= mesh.GetTriangleCount() / 4);
		REQUIRE(reduced.Joints.size() == reduced.Positions.size());
		CHECK(reduced.GetJointCount() == 2);
		for (size_t v = 0; v < reduced.Positions.size(); v++)
			CHECK(reduced.Joints[v].x == (reduced.Positions[v].y > 0.0f ? 1 : 0));
	}
}
