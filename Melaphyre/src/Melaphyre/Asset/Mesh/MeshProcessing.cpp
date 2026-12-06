#include "mppch.h"
#include "MeshProcessing.h"

namespace Melaphyre {

	namespace {

		// A vertex as raw bytes, for exact (bitwise) welding.
		struct VertexKey
		{
			std::array<uint32_t, 3 + 3 + 4 + 2 + 2 + 4 + 2 + 4> Words; // ... joints (4 x u16), weights

			bool operator==(const VertexKey&) const = default;
		};

		struct VertexKeyHash
		{
			size_t operator()(const VertexKey& key) const noexcept
			{
				uint64_t hash = 0xcbf29ce484222325ull;
				for (uint32_t word : key.Words)
				{
					hash ^= word;
					hash *= 0x00000100000001b3ull;
				}
				return static_cast<size_t>(hash);
			}
		};

		template<typename Vector>
		void CopyWords(uint32_t*& out, const Vector& value)
		{
			std::memcpy(out, &value, sizeof(Vector));
			out += sizeof(Vector) / sizeof(uint32_t);
		}

		VertexKey MakeKey(const MeshData& part, uint32_t vertex)
		{
			VertexKey key;
			uint32_t* out = key.Words.data();
			CopyWords(out, part.Positions[vertex]);
			CopyWords(out, part.Normals[vertex]);
			CopyWords(out, part.Tangents[vertex]);
			CopyWords(out, part.UV0[vertex]);
			CopyWords(out, part.UV1[vertex]);
			CopyWords(out, part.Colors[vertex]);
			if (part.IsSkinned())
			{
				CopyWords(out, part.Joints[vertex]);
				CopyWords(out, part.Weights[vertex]);
			}
			else
				std::fill(out, key.Words.data() + key.Words.size(), 0u);
			return key;
		}

		void CopyVertex(const MeshData& source, uint32_t vertex, MeshData& target)
		{
			target.Positions.push_back(source.Positions[vertex]);
			target.Normals.push_back(source.Normals[vertex]);
			target.Tangents.push_back(source.Tangents[vertex]);
			target.UV0.push_back(source.UV0[vertex]);
			target.UV1.push_back(source.UV1[vertex]);
			target.Colors.push_back(source.Colors[vertex]);
			if (source.IsSkinned())
			{
				target.Joints.push_back(source.Joints[vertex]);
				target.Weights.push_back(source.Weights[vertex]);
			}
		}

		bool IsUsable(const glm::vec3& normal)
		{
			return std::isfinite(normal.x) && std::isfinite(normal.y) && std::isfinite(normal.z) && glm::dot(normal, normal) > 1e-20f;
		}

	}

	std::vector<uint32_t> MeshProcessing::TriangulateStrip(std::span<const uint32_t> indices)
	{
		std::vector<uint32_t> triangles;
		if (indices.size() < 3)
			return triangles;
		triangles.reserve((indices.size() - 2) * 3);
		for (size_t i = 0; i + 2 < indices.size(); i++)
		{
			// Triangle i = {v_i, v_(i + 1 + i % 2), v_(i + 2 - i % 2)} keeps every triangle's winding.
			const size_t odd = i % 2;
			triangles.push_back(indices[i]);
			triangles.push_back(indices[i + 1 + odd]);
			triangles.push_back(indices[i + 2 - odd]);
		}
		return triangles;
	}

	std::vector<uint32_t> MeshProcessing::TriangulateFan(std::span<const uint32_t> indices)
	{
		std::vector<uint32_t> triangles;
		if (indices.size() < 3)
			return triangles;
		triangles.reserve((indices.size() - 2) * 3);
		for (size_t i = 0; i + 2 < indices.size(); i++)
		{
			triangles.push_back(indices[i + 1]);
			triangles.push_back(indices[i + 2]);
			triangles.push_back(indices[0]);
		}
		return triangles;
	}

	size_t MeshProcessing::RemoveDegenerateTriangles(std::vector<uint32_t>& indices)
	{
		size_t write = 0;
		size_t removed = 0;
		for (size_t read = 0; read + 2 < indices.size(); read += 3)
		{
			const uint32_t a = indices[read];
			const uint32_t b = indices[read + 1];
			const uint32_t c = indices[read + 2];
			if (a == b || b == c || a == c)
			{
				removed++;
				continue;
			}
			indices[write++] = a;
			indices[write++] = b;
			indices[write++] = c;
		}
		indices.resize(write);
		return removed;
	}

	void MeshProcessing::GenerateFlatNormals(MeshData& part)
	{
		part.FillMissingAttributes();
		MeshData flat;
		const size_t triangleCount = part.Indices.size() / 3;
		for (size_t t = 0; t < triangleCount; t++)
		{
			const uint32_t a = part.Indices[t * 3];
			const uint32_t b = part.Indices[t * 3 + 1];
			const uint32_t c = part.Indices[t * 3 + 2];
			const glm::vec3 cross = glm::cross(part.Positions[b] - part.Positions[a], part.Positions[c] - part.Positions[a]);
			const glm::vec3 normal = IsUsable(cross) ? glm::normalize(cross) : glm::vec3(0.0f, 1.0f, 0.0f);
			for (uint32_t vertex : { a, b, c })
			{
				CopyVertex(part, vertex, flat);
				flat.Normals.back() = normal;
				flat.Indices.push_back(static_cast<uint32_t>(flat.Positions.size() - 1));
			}
		}
		part = std::move(flat);
		WeldVertices(part);
	}

	size_t MeshProcessing::RepairNormals(MeshData& part)
	{
		std::vector<uint32_t> broken;
		for (uint32_t v = 0; v < part.GetVertexCount(); v++)
		{
			if (IsUsable(part.Normals[v]))
				part.Normals[v] = glm::normalize(part.Normals[v]);
			else
				broken.push_back(v);
		}
		if (broken.empty())
			return 0;

		std::vector<glm::vec3> accumulated(part.GetVertexCount(), glm::vec3(0.0f));
		for (size_t t = 0; t + 2 < part.Indices.size(); t += 3)
		{
			const uint32_t a = part.Indices[t];
			const uint32_t b = part.Indices[t + 1];
			const uint32_t c = part.Indices[t + 2];
			// The cross product's length is twice the area: an area-weighted face normal.
			const glm::vec3 cross = glm::cross(part.Positions[b] - part.Positions[a], part.Positions[c] - part.Positions[a]);
			if (!std::isfinite(cross.x) || !std::isfinite(cross.y) || !std::isfinite(cross.z))
				continue;
			accumulated[a] += cross;
			accumulated[b] += cross;
			accumulated[c] += cross;
		}
		for (uint32_t v : broken)
			part.Normals[v] = IsUsable(accumulated[v]) ? glm::normalize(accumulated[v]) : glm::vec3(0.0f, 1.0f, 0.0f);
		return broken.size();
	}

	void MeshProcessing::WeldVertices(MeshData& part)
	{
		part.FillMissingAttributes();
		std::unordered_map<VertexKey, uint32_t, VertexKeyHash> unique;
		unique.reserve(part.Positions.size());
		std::vector<uint32_t> remap(part.Positions.size());

		MeshData welded;
		for (uint32_t v = 0; v < part.GetVertexCount(); v++)
		{
			const auto [it, inserted] = unique.try_emplace(MakeKey(part, v), static_cast<uint32_t>(welded.Positions.size()));
			if (inserted)
				CopyVertex(part, v, welded);
			remap[v] = it->second;
		}
		welded.Indices.reserve(part.Indices.size());
		for (uint32_t index : part.Indices)
			welded.Indices.push_back(remap[index]);
		part = std::move(welded);
	}

	void MeshProcessing::RemoveUnusedVertices(MeshData& part)
	{
		part.FillMissingAttributes();
		std::vector<bool> used(part.Positions.size(), false);
		for (uint32_t index : part.Indices)
			used[index] = true;
		if (std::all_of(used.begin(), used.end(), [](bool value) { return value; }))
			return;

		// Keep the original order of the used vertices.
		std::vector<uint32_t> remap(part.Positions.size(), 0);
		MeshData compact;
		for (uint32_t v = 0; v < part.GetVertexCount(); v++)
		{
			if (!used[v])
				continue;
			remap[v] = static_cast<uint32_t>(compact.Positions.size());
			CopyVertex(part, v, compact);
		}
		compact.Indices.reserve(part.Indices.size());
		for (uint32_t index : part.Indices)
			compact.Indices.push_back(remap[index]);
		part = std::move(compact);
	}

	uint32_t MeshProcessing::AppendPart(MeshData& mesh, const MeshData& part, std::string name, AssetHandle defaultMaterial)
	{
		Submesh submesh;
		submesh.BaseVertex = mesh.GetVertexCount();
		submesh.VertexCount = part.GetVertexCount();
		submesh.IndexOffset = mesh.GetIndexCount();
		submesh.IndexCount = part.GetIndexCount();
		submesh.DefaultMaterial = defaultMaterial;
		submesh.Name = std::move(name);
		for (const glm::vec3& position : part.Positions)
			submesh.Bounds.Expand(position);

		mesh.Positions.insert(mesh.Positions.end(), part.Positions.begin(), part.Positions.end());
		mesh.Normals.insert(mesh.Normals.end(), part.Normals.begin(), part.Normals.end());
		mesh.Tangents.insert(mesh.Tangents.end(), part.Tangents.begin(), part.Tangents.end());
		mesh.UV0.insert(mesh.UV0.end(), part.UV0.begin(), part.UV0.end());
		mesh.UV1.insert(mesh.UV1.end(), part.UV1.begin(), part.UV1.end());
		mesh.Colors.insert(mesh.Colors.end(), part.Colors.begin(), part.Colors.end());
		// A skinned part in an unskinned mesh (or the other way round): vertices without influences
		// follow joint 0.
		if (mesh.IsSkinned() || part.IsSkinned())
		{
			mesh.Joints.resize(submesh.BaseVertex, glm::u16vec4(0));
			mesh.Weights.resize(submesh.BaseVertex, glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
			if (part.IsSkinned())
			{
				mesh.Joints.insert(mesh.Joints.end(), part.Joints.begin(), part.Joints.end());
				mesh.Weights.insert(mesh.Weights.end(), part.Weights.begin(), part.Weights.end());
			}
			else
			{
				mesh.Joints.resize(mesh.Positions.size(), glm::u16vec4(0));
				mesh.Weights.resize(mesh.Positions.size(), glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
			}
		}
		mesh.Indices.insert(mesh.Indices.end(), part.Indices.begin(), part.Indices.end());
		if (submesh.Bounds.IsValid())
			mesh.Bounds.Expand(submesh.Bounds);
		mesh.Submeshes.push_back(std::move(submesh));
		return static_cast<uint32_t>(mesh.Submeshes.size() - 1);
	}

}
