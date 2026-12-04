#include "mppch.h"
#include "JoltShapeCache.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

namespace Melaphyre {

	namespace {

		void AppendHullWireframe(const JPH::ConvexHullShape& hull, CookedMeshCollider& out)
		{
			// Hull points are stored relative to the hull's center of mass.
			const JPH::Vec3 centerOfMass = hull.GetCenterOfMass();
			out.WirePositions.reserve(hull.GetNumPoints());
			for (JPH::uint i = 0; i < hull.GetNumPoints(); i++)
				out.WirePositions.push_back(FromJolt(hull.GetPoint(i) + centerOfMass));

			std::vector<JPH::uint> face;
			for (JPH::uint f = 0; f < hull.GetNumFaces(); f++)
			{
				face.resize(hull.GetNumVerticesInFace(f));
				const JPH::uint count = hull.GetFaceVertices(f, static_cast<JPH::uint>(face.size()), face.data());
				for (JPH::uint k = 0; k < count; k++)
				{
					const uint32_t a = face[k];
					const uint32_t b = face[(k + 1) % count];
					if (a != b)
						out.WireEdges.emplace_back(std::min(a, b), std::max(a, b));
				}
			}
			std::sort(out.WireEdges.begin(), out.WireEdges.end());
			out.WireEdges.erase(std::unique(out.WireEdges.begin(), out.WireEdges.end()), out.WireEdges.end());
		}

		// A box covering the points (degenerate hulls: flat or collinear meshes).
		JPH::Shape::ShapeResult CreateBoundsBox(const std::vector<glm::vec3>& positions, CookedMeshCollider& out)
		{
			glm::vec3 min(std::numeric_limits<float>::max()), max(std::numeric_limits<float>::lowest());
			for (const glm::vec3& position : positions)
			{
				min = glm::min(min, position);
				max = glm::max(max, position);
			}
			const glm::vec3 halfExtents = 0.5f * (max - min);
			const glm::vec3 center = 0.5f * (max + min);
			const float minHalfExtent = std::min({ halfExtents.x, halfExtents.y, halfExtents.z });

			for (uint32_t i = 0; i < 8; i++)
				out.WirePositions.push_back(center + glm::vec3(i & 1u ? halfExtents.x : -halfExtents.x, i & 2u ? halfExtents.y : -halfExtents.y, i & 4u ? halfExtents.z : -halfExtents.z));
			out.WireEdges = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };

			JPH::BoxShapeSettings box(ToJolt(halfExtents), std::min(DefaultConvexRadius, 0.2f * minHalfExtent));
			JPH::Shape::ShapeResult result = box.Create();
			if (result.HasError() || glm::all(glm::equal(center, glm::vec3(0.0f))))
				return result;
			JPH::RotatedTranslatedShapeSettings translated(ToJolt(center), JPH::Quat::sIdentity(), result.Get());
			return translated.Create();
		}

	}

	void JoltShapeCache::SetProvider(MeshColliderProvider provider)
	{
		m_Provider = std::move(provider);
		m_Entries.clear();
	}

	const CookedMeshCollider& JoltShapeCache::Get(AssetHandle mesh, bool convex)
	{
		const auto key = std::make_pair(mesh, convex);
		auto it = m_Entries.find(key);
		if (it == m_Entries.end())
			it = m_Entries.emplace(key, Cook(mesh, convex)).first;
		return it->second;
	}

	void JoltShapeCache::Invalidate(AssetHandle mesh)
	{
		m_Entries.erase(std::make_pair(mesh, false));
		m_Entries.erase(std::make_pair(mesh, true));
	}

	void JoltShapeCache::Clear()
	{
		m_Entries.clear();
	}

	CookedMeshCollider JoltShapeCache::Cook(AssetHandle mesh, bool convex) const
	{
		MP_PROFILE_FUNCTION();

		CookedMeshCollider cooked;
		if (!m_Provider)
		{
			cooked.Error = "no mesh data provider is connected to physics";
			return cooked;
		}

		Result<MeshColliderData> data = m_Provider(mesh);
		if (data.IsError())
		{
			cooked.Error = data.GetError();
			return cooked;
		}
		const std::string name = data->Name.empty() ? fmt::format("mesh {}", mesh) : data->Name;
		const std::vector<glm::vec3>& positions = data->Positions;
		for (const glm::vec3& position : positions)
		{
			if (!Math::IsFinite(position))
			{
				cooked.Error = fmt::format("'{}' has non-finite vertex positions", name);
				return cooked;
			}
		}
		if (positions.empty())
		{
			cooked.Error = fmt::format("'{}' has no vertices", name);
			return cooked;
		}

		if (convex)
		{
			JPH::Array<JPH::Vec3> points;
			points.reserve(positions.size());
			for (const glm::vec3& position : positions)
				points.push_back(ToJolt(position));
			JPH::ConvexHullShapeSettings settings(points, JPH::cDefaultConvexRadius);
			JPH::Shape::ShapeResult result = settings.Create();
			if (result.IsValid())
			{
				cooked.Shape = result.Get();
				AppendHullWireframe(static_cast<const JPH::ConvexHullShape&>(*cooked.Shape), cooked);
				return cooked;
			}

			cooked.Warning = fmt::format("the convex hull of '{}' is degenerate ({}); a box around it is used instead", name, result.GetError().c_str());
			JPH::Shape::ShapeResult box = CreateBoundsBox(positions, cooked);
			if (box.HasError())
			{
				cooked.Error = fmt::format("'{}' has no usable convex shape: {}", name, box.GetError().c_str());
				cooked.WirePositions.clear();
				cooked.WireEdges.clear();
				return cooked;
			}
			cooked.Shape = box.Get();
			return cooked;
		}

		const std::vector<uint32_t>& indices = data->Indices;
		JPH::VertexList vertices;
		vertices.reserve(positions.size());
		for (const glm::vec3& position : positions)
			vertices.push_back(JPH::Float3(position.x, position.y, position.z));
		JPH::IndexedTriangleList triangles;
		triangles.reserve(indices.size() / 3);
		for (size_t i = 0; i + 2 < indices.size(); i += 3)
		{
			if (indices[i] < positions.size() && indices[i + 1] < positions.size() && indices[i + 2] < positions.size())
				triangles.push_back(JPH::IndexedTriangle(indices[i], indices[i + 1], indices[i + 2], 0));
		}
		if (triangles.empty())
		{
			cooked.Error = fmt::format("'{}' has no triangles", name);
			return cooked;
		}

		JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
		JPH::Shape::ShapeResult result = settings.Create();
		if (result.HasError())
		{
			cooked.Error = fmt::format("'{}' cannot be used as a mesh collider: {}", name, result.GetError().c_str());
			return cooked;
		}
		cooked.Shape = result.Get();
		cooked.WirePositions = positions;
		cooked.WireEdges = BuildUniqueEdges(indices, positions.size());
		return cooked;
	}

}
