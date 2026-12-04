#include "mppch.h"
#include "PrimitiveMeshes.h"

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		constexpr uint32_t Segments = 32;
		constexpr double Pi = glm::pi<double>();
		constexpr double TwoPi = 2.0 * glm::pi<double>();

		// Collects vertices computed in double precision and rounds them to float once.
		class PrimitiveBuilder
		{
		public:
			uint32_t AddVertex(const glm::dvec3& position, const glm::dvec3& normal, const glm::dvec3& tangent, const glm::dvec2& uv)
			{
				m_Data.Positions.push_back(glm::vec3(position));
				m_Data.Normals.push_back(glm::vec3(glm::normalize(normal)));
				m_Data.Tangents.push_back(glm::vec4(glm::vec3(glm::normalize(tangent)), 1.0f));
				m_Data.UV0.push_back(glm::vec2(uv));
				return static_cast<uint32_t>(m_Data.Positions.size() - 1);
			}

			void AddTriangle(uint32_t a, uint32_t b, uint32_t c)
			{
				m_Data.Indices.insert(m_Data.Indices.end(), { a, b, c });
			}

			// The grid rule: a top-left, b top-right, c bottom-left, d bottom-right in UV space give the
			// counter-clockwise triangles (a, c, d) and (a, d, b) when u grows rightwards and v downwards
			// as seen from outside.
			void AddQuad(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
			{
				AddTriangle(a, c, d);
				AddTriangle(a, d, b);
			}

			MeshData Finish()
			{
				m_Data.UV1 = m_Data.UV0;
				m_Data.Colors.assign(m_Data.Positions.size(), glm::vec4(1.0f));
				Submesh submesh;
				submesh.IndexCount = m_Data.GetIndexCount();
				submesh.VertexCount = m_Data.GetVertexCount();
				m_Data.Submeshes = { submesh };
				m_Data.ComputeBounds();
				return std::move(m_Data);
			}
		private:
			MeshData m_Data;
		};

		// The angle of segment `i`; i == Segments maps to 0 so seam vertices are bitwise identical.
		double SegmentAngle(uint32_t i)
		{
			return TwoPi * static_cast<double>(i % Segments) / Segments;
		}

		glm::dvec3 AroundY(double phi)
		{
			return glm::dvec3(std::sin(phi), 0.0, std::cos(phi));
		}

		glm::dvec3 TangentAroundY(double phi)
		{
			return glm::dvec3(std::cos(phi), 0.0, -std::sin(phi));
		}

		uint32_t AddRing(PrimitiveBuilder& builder, double theta, double radius, double centerY, double v)
		{
			uint32_t first = 0;
			for (uint32_t i = 0; i <= Segments; i++)
			{
				const double phi = SegmentAngle(i);
				const glm::dvec3 normal(std::sin(theta) * std::sin(phi), std::cos(theta), std::sin(theta) * std::cos(phi));
				const uint32_t vertex = builder.AddVertex(glm::dvec3(0.0, centerY, 0.0) + radius * normal, normal, TangentAroundY(phi), { static_cast<double>(i) / Segments, v });
				if (i == 0)
					first = vertex;
			}
			return first;
		}

		uint32_t AddPole(PrimitiveBuilder& builder, double y, bool top)
		{
			uint32_t first = 0;
			for (uint32_t i = 0; i < Segments; i++)
			{
				const double phi = TwoPi * (static_cast<double>(i) + 0.5) / Segments;
				const uint32_t vertex = builder.AddVertex({ 0.0, y, 0.0 }, { 0.0, top ? 1.0 : -1.0, 0.0 }, TangentAroundY(phi), { (static_cast<double>(i) + 0.5) / Segments, top ? 0.0 : 1.0 });
				if (i == 0)
					first = vertex;
			}
			return first;
		}

		struct Ring
		{
			double Theta = 0.0;   // polar angle from +Y
			double CenterY = 0.0; // centre of the sphere the ring lies on
			double V = 0.0;
		};

		// A closed surface of revolution: a top pole, rings of 33 vertices (seam duplicated), a
		// bottom pole. Poles have one vertex per segment so each fan triangle gets its own UV.
		void AddRoundedSurface(PrimitiveBuilder& builder, double radius, const std::vector<Ring>& rings, double topY, double bottomY)
		{
			const uint32_t topPole = AddPole(builder, topY, true);
			std::vector<uint32_t> ringStarts;
			for (const Ring& ring : rings)
				ringStarts.push_back(AddRing(builder, ring.Theta, radius, ring.CenterY, ring.V));
			const uint32_t bottomPole = AddPole(builder, bottomY, false);

			for (uint32_t i = 0; i < Segments; i++)
				builder.AddTriangle(topPole + i, ringStarts.front() + i, ringStarts.front() + i + 1);
			for (size_t r = 0; r + 1 < ringStarts.size(); r++)
			{
				for (uint32_t i = 0; i < Segments; i++)
					builder.AddQuad(ringStarts[r] + i, ringStarts[r] + i + 1, ringStarts[r + 1] + i, ringStarts[r + 1] + i + 1);
			}
			for (uint32_t i = 0; i < Segments; i++)
				builder.AddTriangle(ringStarts.back() + i, bottomPole + i, ringStarts.back() + i + 1);
		}

		// A flat disc of radius 0.5 at height y facing +Y (top) or -Y. Planar UVs as seen from outside.
		void AddCap(PrimitiveBuilder& builder, double y, bool top)
		{
			const glm::dvec3 normal(0.0, top ? 1.0 : -1.0, 0.0);
			const uint32_t centre = builder.AddVertex({ 0.0, y, 0.0 }, normal, { 1.0, 0.0, 0.0 }, { 0.5, 0.5 });
			for (uint32_t i = 0; i < Segments; i++)
			{
				const glm::dvec3 rim = 0.5 * AroundY(SegmentAngle(i));
				builder.AddVertex({ rim.x, y, rim.z }, normal, { 1.0, 0.0, 0.0 }, { 0.5 + rim.x, top ? 0.5 + rim.z : 0.5 - rim.z });
			}
			for (uint32_t i = 0; i < Segments; i++)
			{
				const uint32_t current = centre + 1 + i;
				const uint32_t next = centre + 1 + (i + 1) % Segments;
				if (top)
					builder.AddTriangle(centre, current, next);
				else
					builder.AddTriangle(centre, next, current);
			}
		}

	}

	MeshData PrimitiveMeshes::CreateCube()
	{
		struct Face
		{
			glm::dvec3 Normal;
			glm::dvec3 Right; // u direction
			glm::dvec3 Up;    // -v direction
		};
		constexpr Face faces[] = {
			{ { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } },
			{ { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
			{ { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
			{ { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
			{ { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },
			{ { 0, 0, -1 }, { -1, 0, 0 }, { 0, 1, 0 } },
		};

		PrimitiveBuilder builder;
		for (const Face& face : faces)
		{
			const glm::dvec3 centre = 0.5 * face.Normal;
			const uint32_t topLeft = builder.AddVertex(centre - 0.5 * face.Right + 0.5 * face.Up, face.Normal, face.Right, { 0.0, 0.0 });
			const uint32_t topRight = builder.AddVertex(centre + 0.5 * face.Right + 0.5 * face.Up, face.Normal, face.Right, { 1.0, 0.0 });
			const uint32_t bottomLeft = builder.AddVertex(centre - 0.5 * face.Right - 0.5 * face.Up, face.Normal, face.Right, { 0.0, 1.0 });
			const uint32_t bottomRight = builder.AddVertex(centre + 0.5 * face.Right - 0.5 * face.Up, face.Normal, face.Right, { 1.0, 1.0 });
			builder.AddQuad(topLeft, topRight, bottomLeft, bottomRight);
		}
		return builder.Finish();
	}

	MeshData PrimitiveMeshes::CreateSphere()
	{
		constexpr uint32_t ringCount = 16;
		std::vector<Ring> rings;
		for (uint32_t j = 1; j < ringCount; j++)
		{
			const double theta = Pi * j / ringCount;
			rings.push_back({ theta, 0.0, static_cast<double>(j) / ringCount });
		}
		PrimitiveBuilder builder;
		AddRoundedSurface(builder, 0.5, rings, 0.5, -0.5);
		return builder.Finish();
	}

	MeshData PrimitiveMeshes::CreatePlane()
	{
		constexpr uint32_t cells = 10;
		PrimitiveBuilder builder;
		for (uint32_t j = 0; j <= cells; j++)
		{
			for (uint32_t i = 0; i <= cells; i++)
			{
				const double u = static_cast<double>(i) / cells;
				const double v = static_cast<double>(j) / cells;
				builder.AddVertex({ -5.0 + 10.0 * u, 0.0, -5.0 + 10.0 * v }, { 0.0, 1.0, 0.0 }, { 1.0, 0.0, 0.0 }, { u, v });
			}
		}
		for (uint32_t j = 0; j < cells; j++)
		{
			for (uint32_t i = 0; i < cells; i++)
			{
				const uint32_t a = j * (cells + 1) + i;
				builder.AddQuad(a, a + 1, a + cells + 1, a + cells + 2);
			}
		}
		return builder.Finish();
	}

	MeshData PrimitiveMeshes::CreateQuad()
	{
		PrimitiveBuilder builder;
		const glm::dvec3 normal(0.0, 0.0, 1.0);
		const glm::dvec3 tangent(1.0, 0.0, 0.0);
		const uint32_t topLeft = builder.AddVertex({ -0.5, 0.5, 0.0 }, normal, tangent, { 0.0, 0.0 });
		const uint32_t topRight = builder.AddVertex({ 0.5, 0.5, 0.0 }, normal, tangent, { 1.0, 0.0 });
		const uint32_t bottomLeft = builder.AddVertex({ -0.5, -0.5, 0.0 }, normal, tangent, { 0.0, 1.0 });
		const uint32_t bottomRight = builder.AddVertex({ 0.5, -0.5, 0.0 }, normal, tangent, { 1.0, 1.0 });
		builder.AddQuad(topLeft, topRight, bottomLeft, bottomRight);
		return builder.Finish();
	}

	MeshData PrimitiveMeshes::CreateCylinder()
	{
		PrimitiveBuilder builder;
		uint32_t rows[2] = {};
		for (uint32_t row = 0; row < 2; row++)
		{
			const double v = static_cast<double>(row);
			for (uint32_t i = 0; i <= Segments; i++)
			{
				const double phi = SegmentAngle(i);
				const glm::dvec3 around = AroundY(phi);
				const uint32_t vertex = builder.AddVertex({ 0.5 * around.x, 1.0 - 2.0 * v, 0.5 * around.z }, around, TangentAroundY(phi), { static_cast<double>(i) / Segments, v });
				if (i == 0)
					rows[row] = vertex;
			}
		}
		for (uint32_t i = 0; i < Segments; i++)
			builder.AddQuad(rows[0] + i, rows[0] + i + 1, rows[1] + i, rows[1] + i + 1);
		AddCap(builder, 1.0, true);
		AddCap(builder, -1.0, false);
		return builder.Finish();
	}

	MeshData PrimitiveMeshes::CreateCapsule()
	{
		constexpr uint32_t hemisphereRings = 8;
		constexpr double radius = 0.5;
		constexpr double cylinderLength = 1.0;
		const double quarterArc = radius * Pi / 2.0;
		const double totalArc = 2.0 * quarterArc + cylinderLength;

		std::vector<Ring> rings;
		for (uint32_t k = 1; k <= hemisphereRings; k++)
		{
			const double theta = Pi / 2.0 * k / hemisphereRings;
			rings.push_back({ theta, 0.5, radius * theta / totalArc });
		}
		for (uint32_t k = 0; k < hemisphereRings; k++)
		{
			const double theta = Pi / 2.0 + Pi / 2.0 * k / hemisphereRings;
			rings.push_back({ theta, -0.5, (quarterArc + cylinderLength + radius * (theta - Pi / 2.0)) / totalArc });
		}
		PrimitiveBuilder builder;
		AddRoundedSurface(builder, radius, rings, 1.0, -1.0);
		return builder.Finish();
	}

	MeshData PrimitiveMeshes::CreateCone()
	{
		// One apex vertex per segment (each with the side normal of its segment's middle) so the
		// shading does not pinch at the tip.
		PrimitiveBuilder cone;
		uint32_t apexStart = 0;
		for (uint32_t i = 0; i < Segments; i++)
		{
			const double phi = TwoPi * (static_cast<double>(i) + 0.5) / Segments;
			const glm::dvec3 around = AroundY(phi);
			const uint32_t vertex = cone.AddVertex({ 0.0, 0.5, 0.0 }, { around.x, 0.5, around.z }, TangentAroundY(phi), { (static_cast<double>(i) + 0.5) / Segments, 0.0 });
			if (i == 0)
				apexStart = vertex;
		}
		uint32_t baseStart = 0;
		for (uint32_t i = 0; i <= Segments; i++)
		{
			const double phi = SegmentAngle(i);
			const glm::dvec3 around = AroundY(phi);
			const uint32_t vertex = cone.AddVertex({ 0.5 * around.x, -0.5, 0.5 * around.z }, { around.x, 0.5, around.z }, TangentAroundY(phi), { static_cast<double>(i) / Segments, 1.0 });
			if (i == 0)
				baseStart = vertex;
		}
		for (uint32_t i = 0; i < Segments; i++)
			cone.AddTriangle(apexStart + i, baseStart + i, baseStart + i + 1);
		AddCap(cone, -0.5, false);
		return cone.Finish();
	}

	MeshData PrimitiveMeshes::CreateTorus()
	{
		constexpr uint32_t tubeSegments = 16;
		constexpr double majorRadius = 0.375;
		constexpr double minorRadius = 0.125;

		PrimitiveBuilder builder;
		for (uint32_t j = 0; j <= tubeSegments; j++)
		{
			const double v = static_cast<double>(j) / tubeSegments;
			// Minus so v grows downwards on the outer side; j == tubeSegments maps to 0 for the seam.
			const double psi = -TwoPi * static_cast<double>(j % tubeSegments) / tubeSegments;
			for (uint32_t i = 0; i <= Segments; i++)
			{
				const double phi = SegmentAngle(i);
				const double ring = majorRadius + minorRadius * std::cos(psi);
				const glm::dvec3 position(ring * std::sin(phi), minorRadius * std::sin(psi), ring * std::cos(phi));
				const glm::dvec3 normal(std::cos(psi) * std::sin(phi), std::sin(psi), std::cos(psi) * std::cos(phi));
				builder.AddVertex(position, normal, TangentAroundY(phi), { static_cast<double>(i) / Segments, v });
			}
		}
		for (uint32_t j = 0; j < tubeSegments; j++)
		{
			for (uint32_t i = 0; i < Segments; i++)
			{
				const uint32_t a = j * (Segments + 1) + i;
				builder.AddQuad(a, a + 1, a + Segments + 1, a + Segments + 2);
			}
		}
		return builder.Finish();
	}

}
