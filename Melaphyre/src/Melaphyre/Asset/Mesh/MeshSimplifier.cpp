#include "mppch.h"
#include "MeshSimplifier.h"

#include "Melaphyre/Asset/Mesh/MeshProcessing.h"

#include <meshoptimizer.h>

namespace Melaphyre {

	namespace {

		// What the simplifier preserves next to the shape: normal, UV and colour, one row per vertex.
		struct VertexAttributes
		{
			static constexpr size_t Count = 9;

			float Values[Count] = {};
		};

		// The worst acceptable error relative to the mesh's size: the triangle count decides, not the error.
		constexpr float MaxError = 1.0f;
		// A result this much above its target is tried again with fewer restrictions.
		constexpr float RetryRatio = 1.1f;

		// A submesh as a mesh of its own, without submeshes.
		MeshData ExtractPart(const MeshData& mesh, const Submesh& submesh)
		{
			const auto vertices = [&submesh](const auto& source, auto& target) {
				if (!source.empty())
					target.assign(source.begin() + submesh.BaseVertex, source.begin() + submesh.BaseVertex + submesh.VertexCount);
			};
			MeshData part;
			vertices(mesh.Positions, part.Positions);
			vertices(mesh.Normals, part.Normals);
			vertices(mesh.Tangents, part.Tangents);
			vertices(mesh.UV0, part.UV0);
			vertices(mesh.UV1, part.UV1);
			vertices(mesh.Colors, part.Colors);
			vertices(mesh.Joints, part.Joints);
			vertices(mesh.Weights, part.Weights);
			part.Indices.assign(mesh.Indices.begin() + submesh.IndexOffset, mesh.Indices.begin() + submesh.IndexOffset + submesh.IndexCount);
			return part;
		}

		void SimplifyPart(MeshData& part, size_t targetIndices)
		{
			std::vector<VertexAttributes> attributes(part.Positions.size());
			glm::vec2 smallest(std::numeric_limits<float>::max());
			glm::vec2 largest(std::numeric_limits<float>::lowest());
			for (size_t v = 0; v < attributes.size(); v++)
			{
				const glm::vec3& normal = part.Normals[v];
				const glm::vec2& uv = part.UV0[v];
				const glm::vec4& color = part.Colors[v];
				attributes[v] = { { normal.x, normal.y, normal.z, uv.x, uv.y, color.r, color.g, color.b, color.a } };
				smallest = glm::min(smallest, uv);
				largest = glm::max(largest, uv);
			}
			// Tiled textures have large coordinates: scaled back, they weigh like one that covers the mesh once.
			const glm::vec2 extent = largest - smallest;
			const float uvWeight = 0.5f / std::max({ extent.x, extent.y, 1.0f });
			const float weights[VertexAttributes::Count] = { 0.5f, 0.5f, 0.5f, uvWeight, uvWeight, 0.25f, 0.25f, 0.25f, 0.25f };

			const auto simplify = [&](unsigned int options) {
				std::vector<uint32_t> indices(part.Indices.size());
				const size_t count = meshopt_simplifyWithAttributes(indices.data(), part.Indices.data(), part.Indices.size(), &part.Positions[0].x, part.Positions.size(), sizeof(glm::vec3), attributes[0].Values,
					sizeof(VertexAttributes), weights, VertexAttributes::Count, nullptr, targetIndices, MaxError, options, nullptr);
				indices.resize(count);
				return indices;
			};

			std::vector<uint32_t> indices = simplify(meshopt_SimplifyPrune);
			// Seams in the normals and UVs hold the first try back: let triangles collapse across them.
			if (static_cast<float>(indices.size()) > static_cast<float>(targetIndices) * RetryRatio)
			{
				std::vector<uint32_t> permissive = simplify(meshopt_SimplifyPrune | meshopt_SimplifyPermissive);
				if (!permissive.empty() && permissive.size() < indices.size())
					indices = std::move(permissive);
			}
			if (indices.empty())
				return;
			part.Indices.resize(indices.size());
			meshopt_optimizeVertexCache(part.Indices.data(), indices.data(), indices.size(), part.Positions.size());
			MeshProcessing::RemoveUnusedVertices(part);
		}

	}

	MeshData MeshSimplifier::Simplify(const MeshData& mesh, uint32_t targetTriangles)
	{
		MP_PROFILE_FUNCTION();

		const uint32_t triangles = mesh.GetTriangleCount();
		if (triangles == 0 || targetTriangles >= triangles)
			return mesh;

		MeshData source = mesh;
		source.FillMissingAttributes();
		const double ratio = static_cast<double>(targetTriangles) / triangles;
		MeshData result;
		for (const Submesh& submesh : source.Submeshes)
		{
			MeshData part = ExtractPart(source, submesh);
			const size_t target = std::max<size_t>(static_cast<size_t>(submesh.IndexCount / 3 * ratio), 1) * 3;
			if (part.Indices.size() > target)
				SimplifyPart(part, target);
			MeshProcessing::AppendPart(result, part, submesh.Name, submesh.DefaultMaterial);
		}
		result.ComputeBounds();
		if (result.IsSkinned())
			result.ComputeJointBounds();
		return result;
	}

}
