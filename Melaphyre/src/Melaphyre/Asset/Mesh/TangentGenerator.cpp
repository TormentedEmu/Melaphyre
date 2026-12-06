#include "mppch.h"
#include "TangentGenerator.h"

#include <mikktspace.h>

namespace Melaphyre {

	namespace {

		struct MikkContext
		{
			const MeshData* Part = nullptr;
			const std::vector<glm::vec2>* UVs = nullptr;
			std::vector<glm::vec4>* Corners = nullptr;
		};

		const MikkContext& GetContext(const SMikkTSpaceContext* context)
		{
			return *static_cast<const MikkContext*>(context->m_pUserData);
		}

		uint32_t VertexIndex(const MikkContext& context, int face, int vert)
		{
			return context.Part->Indices[static_cast<size_t>(face) * 3 + static_cast<size_t>(vert)];
		}

		int GetNumFaces(const SMikkTSpaceContext* context)
		{
			return static_cast<int>(GetContext(context).Part->Indices.size() / 3);
		}

		int GetNumVerticesOfFace(const SMikkTSpaceContext*, int)
		{
			return 3;
		}

		void GetPosition(const SMikkTSpaceContext* context, float out[], int face, int vert)
		{
			const MikkContext& c = GetContext(context);
			const glm::vec3& position = c.Part->Positions[VertexIndex(c, face, vert)];
			out[0] = position.x;
			out[1] = position.y;
			out[2] = position.z;
		}

		void GetNormal(const SMikkTSpaceContext* context, float out[], int face, int vert)
		{
			const MikkContext& c = GetContext(context);
			const glm::vec3& normal = c.Part->Normals[VertexIndex(c, face, vert)];
			out[0] = normal.x;
			out[1] = normal.y;
			out[2] = normal.z;
		}

		void GetTexCoord(const SMikkTSpaceContext* context, float out[], int face, int vert)
		{
			const MikkContext& c = GetContext(context);
			const glm::vec2& uv = (*c.UVs)[VertexIndex(c, face, vert)];
			out[0] = uv.x;
			out[1] = 1.0f - uv.y; // glTF v points down, MikkTSpace expects v up
		}

		void SetTSpaceBasic(const SMikkTSpaceContext* context, const float tangent[], float sign, int face, int vert)
		{
			const MikkContext& c = GetContext(context);
			(*c.Corners)[static_cast<size_t>(face) * 3 + static_cast<size_t>(vert)] = glm::vec4(tangent[0], tangent[1], tangent[2], sign < 0.0f ? -1.0f : 1.0f);
		}

		// Quantized so tiny floating-point differences between compilers cannot change which corners
		// share a vertex.
		struct TangentKey
		{
			int64_t X = 0;
			int64_t Y = 0;
			int64_t Z = 0;
			int32_t W = 1;

			bool operator==(const TangentKey&) const = default;
		};

		TangentKey MakeTangentKey(const glm::vec4& tangent)
		{
			constexpr double scale = 1048576.0; // 2^20
			return { std::llround(tangent.x * scale), std::llround(tangent.y * scale), std::llround(tangent.z * scale), tangent.w < 0.0f ? -1 : 1 };
		}

		bool IsUsableTangent(const glm::vec4& tangent, const glm::vec3& normal)
		{
			const glm::vec3 t(tangent);
			if (!std::isfinite(t.x) || !std::isfinite(t.y) || !std::isfinite(t.z))
				return false;
			const float length = glm::length(t);
			return length > 0.5f && std::abs(glm::dot(t / length, normal)) < 0.99f;
		}

	}

	Result<void> TangentGenerator::GenerateMikkTSpace(MeshData& part, uint32_t uvSet)
	{
		part.FillMissingAttributes();
		if (part.Indices.empty())
			return {};
		if (part.Indices.size() / 3 > static_cast<size_t>(std::numeric_limits<int>::max()))
			return Error("too many triangles for tangent generation");

		std::vector<glm::vec4> corners(part.Indices.size(), glm::vec4(0.0f));
		MikkContext mikkContext;
		mikkContext.Part = &part;
		mikkContext.UVs = uvSet == 1 ? &part.UV1 : &part.UV0;
		mikkContext.Corners = &corners;

		SMikkTSpaceInterface callbacks = {};
		callbacks.m_getNumFaces = &GetNumFaces;
		callbacks.m_getNumVerticesOfFace = &GetNumVerticesOfFace;
		callbacks.m_getPosition = &GetPosition;
		callbacks.m_getNormal = &GetNormal;
		callbacks.m_getTexCoord = &GetTexCoord;
		callbacks.m_setTSpaceBasic = &SetTSpaceBasic;

		SMikkTSpaceContext context = {};
		context.m_pInterface = &callbacks;
		context.m_pUserData = &mikkContext;
		if (!genTangSpaceDefault(&context))
			return Error("MikkTSpace failed (out of memory)");

		// Re-weld: the first tangent seen for a vertex keeps the vertex's index, other tangents for
		// the same vertex create copies appended at the end.
		struct Assignment
		{
			TangentKey Key;
			uint32_t Vertex = 0;
		};
		const uint32_t originalCount = part.GetVertexCount();
		std::vector<std::vector<Assignment>> assignments(originalCount);
		std::vector<glm::vec4> tangents(originalCount, glm::vec4(0.0f));
		std::vector<bool> assigned(originalCount, false);

		for (size_t corner = 0; corner < part.Indices.size(); corner++)
		{
			const uint32_t vertex = part.Indices[corner];
			const glm::vec3& normal = part.Normals[vertex];
			glm::vec4 tangent = corners[corner];
			if (IsUsableTangent(tangent, normal))
			{
				// Orthonormalize against the vertex normal (Gram-Schmidt) and keep the handedness.
				glm::vec3 t = glm::vec3(tangent) - normal * glm::dot(normal, glm::vec3(tangent));
				t = glm::length(t) > 1e-6f ? glm::normalize(t) : glm::vec3(TangentFromNormal(normal));
				tangent = glm::vec4(t, tangent.w);
			}
			else
				tangent = TangentFromNormal(normal);

			const TangentKey key = MakeTangentKey(tangent);
			uint32_t target = vertex;
			if (!assigned[vertex])
			{
				assigned[vertex] = true;
				tangents[vertex] = tangent;
				assignments[vertex].push_back({ key, vertex });
			}
			else
			{
				const auto it = std::find_if(assignments[vertex].begin(), assignments[vertex].end(), [&](const Assignment& assignment) { return assignment.Key == key; });
				if (it != assignments[vertex].end())
					target = it->Vertex;
				else
				{
					target = static_cast<uint32_t>(part.Positions.size());
					part.Positions.push_back(part.Positions[vertex]);
					part.Normals.push_back(part.Normals[vertex]);
					part.UV0.push_back(part.UV0[vertex]);
					part.UV1.push_back(part.UV1[vertex]);
					part.Colors.push_back(part.Colors[vertex]);
					if (part.IsSkinned())
					{
						part.Joints.push_back(part.Joints[vertex]);
						part.Weights.push_back(part.Weights[vertex]);
					}
					tangents.push_back(tangent);
					assignments[vertex].push_back({ key, target });
				}
			}
			part.Indices[corner] = target;
		}

		for (uint32_t v = 0; v < originalCount; v++)
		{
			if (!assigned[v])
				tangents[v] = TangentFromNormal(part.Normals[v]);
		}
		part.Tangents = std::move(tangents);
		return {};
	}

	glm::vec4 TangentGenerator::TangentFromNormal(const glm::vec3& normal)
	{
		const float sign = std::copysign(1.0f, normal.z);
		const float a = -1.0f / (sign + normal.z);
		const float b = normal.x * normal.y * a;
		const glm::vec3 tangent(1.0f + sign * normal.x * normal.x * a, sign * b, -sign * normal.x);
		const float length = glm::length(tangent);
		if (!std::isfinite(length) || length < 1e-6f)
			return glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
		return glm::vec4(tangent / length, 1.0f);
	}

	void TangentGenerator::GenerateFromNormals(MeshData& part)
	{
		part.FillMissingAttributes();
		for (uint32_t v = 0; v < part.GetVertexCount(); v++)
			part.Tangents[v] = TangentFromNormal(part.Normals[v]);
	}

}
