#include "mppch.h"
#include "NavMeshData.h"

#include <DetourNavMesh.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>
#include <string_view>
#include <tuple>

// Detour reads its tile data in place and trusts every count and index in it; this file is the only gate
// between a .navmesh file and Detour (Docs/Design/Navigation.md §3.2).

namespace Melaphyre {

	static_assert(std::endian::native == std::endian::little, "navmesh files are little-endian, like Detour's in-memory data on every supported platform");

	namespace {

		constexpr char FileMagic[8] = { 'M', 'P', 'N', 'A', 'V', 'M', 'S', 'H' };
		constexpr size_t SettingsCount = 7;
		constexpr size_t FileHeaderSize = sizeof(FileMagic) + sizeof(uint32_t) + SettingsCount * sizeof(float) + sizeof(uint32_t);

		// Limits far above what a single-tile bake produces, low enough that no size computation overflows.
		constexpr int MaxVertices = 0xFFFF;   // polygon vertex indices are 16-bit
		constexpr int MaxPolygons = 0x7FFF;   // neighbour links are 15-bit (bit 15 marks external links)
		constexpr int MaxDetailCount = 1 << 22;
		constexpr int MaxLinks = 1 << 22;
		// Coordinates and tile sizes that keep Detour's arithmetic finite and its tile loops short: Detour
		// divides by the tile's width and depth and loops over every tile cell a query box touches.
		constexpr float MaxCoordinate = 1.0e6f;
		constexpr float MinTileSize = 0.5f;
		constexpr float MaxTileSize = 1.0e5f;
		// Detour's detail triangle edge flags (DT_DETAIL_EDGE_BOUNDARY for each of the three edges).
		constexpr uint8_t AnyBoundaryEdge = DT_DETAIL_EDGE_BOUNDARY | (DT_DETAIL_EDGE_BOUNDARY << 2) | (DT_DETAIL_EDGE_BOUNDARY << 4);

		constexpr size_t Align4(size_t value)
		{
			return (value + 3) & ~static_cast<size_t>(3);
		}

		template<typename T>
		T ReadAt(std::span<const uint8_t> bytes, size_t offset)
		{
			T value;
			std::memcpy(&value, bytes.data() + offset, sizeof(T));
			return value;
		}

		bool IsFinite(const float* values, size_t count)
		{
			for (size_t i = 0; i < count; i++)
			{
				if (!std::isfinite(values[i]))
					return false;
			}
			return true;
		}

		// Finite and within MaxCoordinate of the origin.
		bool IsInRange(const float* values, size_t count)
		{
			for (size_t i = 0; i < count; i++)
			{
				if (!std::isfinite(values[i]) || std::abs(values[i]) > MaxCoordinate)
					return false;
			}
			return true;
		}

		// The bake settings within the NavMeshSurface's ranges (the query and crowd sizes come from them).
		Result<void> ValidateSettings(const NavMeshBakeSettings& settings)
		{
			struct Range
			{
				float Value;
				float Minimum;
				float Maximum;
				const char* Name;
			};
			const Range ranges[] = { { settings.AgentRadius, 0.0f, 50.0f, "AgentRadius" }, { settings.AgentHeight, 0.01f, 100.0f, "AgentHeight" }, { settings.MaxSlope, 0.0f, 89.0f, "MaxSlope" },
				{ settings.StepHeight, 0.0f, 50.0f, "StepHeight" }, { settings.CellSize, 0.01f, 10.0f, "CellSize" }, { settings.CellHeight, 0.005f, 10.0f, "CellHeight" },
				{ settings.MinRegionArea, 0.0f, 10000.0f, "MinRegionArea" } };
			for (const Range& range : ranges)
			{
				if (!std::isfinite(range.Value) || range.Value < range.Minimum || range.Value > range.Maximum)
					return Error("the bake setting {} ({}) must be {} to {}", range.Name, range.Value, range.Minimum, range.Maximum);
			}
			return {};
		}

		// The byte offset of each array, as dtNavMesh::addTile lays them out.
		struct TileLayout
		{
			size_t Verts = 0;
			size_t Polys = 0;
			size_t Links = 0;
			size_t DetailMeshes = 0;
			size_t DetailVerts = 0;
			size_t DetailTris = 0;
			size_t BvTree = 0;
			size_t OffMeshCons = 0;
			size_t End = 0;
		};

		TileLayout ComputeLayout(const dtMeshHeader& header)
		{
			TileLayout layout;
			size_t offset = Align4(sizeof(dtMeshHeader));
			auto next = [&offset](size_t size) {
				const size_t start = offset;
				offset += Align4(size);
				return start;
			};
			layout.Verts = next(sizeof(float) * 3 * static_cast<size_t>(header.vertCount));
			layout.Polys = next(sizeof(dtPoly) * static_cast<size_t>(header.polyCount));
			layout.Links = next(sizeof(dtLink) * static_cast<size_t>(header.maxLinkCount));
			layout.DetailMeshes = next(sizeof(dtPolyDetail) * static_cast<size_t>(header.detailMeshCount));
			layout.DetailVerts = next(sizeof(float) * 3 * static_cast<size_t>(header.detailVertCount));
			layout.DetailTris = next(4 * static_cast<size_t>(header.detailTriCount));
			layout.BvTree = next(sizeof(dtBVNode) * static_cast<size_t>(header.bvNodeCount));
			layout.OffMeshCons = next(sizeof(dtOffMeshConnection) * static_cast<size_t>(header.offMeshConCount));
			layout.End = offset;
			return layout;
		}

		Result<void> CheckCount(int value, int maximum, std::string_view name)
		{
			if (value < 0 || value > maximum)
				return Error("the tile's {} ({}) must be 0 to {}", name, value, maximum);
			return {};
		}

	}

	Result<void> ValidateNavMeshTile(std::span<const uint8_t> tileData)
	{
		if (tileData.size() < sizeof(dtMeshHeader))
			return Error("the tile data is {} bytes, shorter than its header ({} bytes)", tileData.size(), sizeof(dtMeshHeader));
		const dtMeshHeader header = ReadAt<dtMeshHeader>(tileData, 0);
		if (header.magic != DT_NAVMESH_MAGIC)
			return Error("the tile data is not a Detour navmesh tile (wrong magic)");
		if (header.version != DT_NAVMESH_VERSION)
			return Error("the tile data has Detour version {} (this engine reads {})", header.version, DT_NAVMESH_VERSION);
		if (header.x != 0 || header.y != 0 || header.layer != 0)
			return Error("the tile is at ({}, {}, {}); a baked navmesh is one tile at (0, 0, 0)", header.x, header.y, header.layer);
		for (const auto& [value, maximum, name] : { std::tuple{ header.vertCount, MaxVertices, "vertex count" }, std::tuple{ header.polyCount, MaxPolygons, "polygon count" },
				 std::tuple{ header.maxLinkCount, MaxLinks, "link count" }, std::tuple{ header.detailMeshCount, MaxPolygons, "detail mesh count" },
				 std::tuple{ header.detailVertCount, MaxDetailCount, "detail vertex count" }, std::tuple{ header.detailTriCount, MaxDetailCount, "detail triangle count" },
				 std::tuple{ header.bvNodeCount, 2 * MaxPolygons, "bounding volume node count" }, std::tuple{ header.offMeshConCount, MaxPolygons, "off-mesh connection count" } })
		{
			if (Result<void> valid = CheckCount(value, maximum, name); valid.IsError())
				return valid;
		}
		if (header.polyCount == 0)
			return Error("the navmesh has no polygons (nothing walkable was baked)");
		// addTile writes links[maxLinkCount - 1].
		if (header.maxLinkCount < 1)
			return Error("the tile has no link storage (maxLinkCount {})", header.maxLinkCount);
		// Bakes make no off-mesh connections (links are a non-goal): files with them are refused.
		if (header.offMeshConCount != 0)
			return Error("the tile has {} off-mesh connections; navmeshes have none", header.offMeshConCount);
		if (header.offMeshBase != header.polyCount)
			return Error("the off-mesh connections start at polygon {} of {}", header.offMeshBase, header.polyCount);
		if (header.detailMeshCount != header.offMeshBase)
			return Error("the tile has {} detail meshes for {} ground polygons", header.detailMeshCount, header.offMeshBase);
		if (header.bvNodeCount > 2 * header.polyCount)
			return Error("the tile has {} bounding volume nodes for {} polygons", header.bvNodeCount, header.polyCount);
		const float values[] = { header.walkableHeight, header.walkableRadius, header.walkableClimb, header.bvQuantFactor };
		if (!IsFinite(header.bmin, 3) || !IsFinite(header.bmax, 3) || !IsFinite(values, std::size(values)))
			return Error("the tile header has values that are not finite");
		if (header.walkableHeight < 0.0f || header.walkableRadius < 0.0f || header.walkableClimb < 0.0f || header.bvQuantFactor <= 0.0f)
			return Error("the tile header has negative agent sizes or a bounding volume scale of 0");
		for (int axis = 0; axis < 3; axis++)
		{
			if (header.bmin[axis] > header.bmax[axis])
				return Error("the tile's bounds are inverted");
		}
		if (!IsInRange(header.bmin, 3) || !IsInRange(header.bmax, 3))
			return Error("the tile's bounds are more than {} m from the origin", MaxCoordinate);
		for (int axis : { 0, 2 })
		{
			const float size = header.bmax[axis] - header.bmin[axis];
			if (size < MinTileSize || size > MaxTileSize)
				return Error("the tile is {} m along {} (it must be {} to {} m)", size, axis == 0 ? "x" : "z", MinTileSize, MaxTileSize);
		}
		for (int axis = 0; axis < 3; axis++)
		{
			// Detour quantizes positions in the tile to 16 bits for its bounding volumes.
			if (header.bvQuantFactor * (header.bmax[axis] - header.bmin[axis]) > 65535.0f)
				return Error("the tile's bounding volume scale ({}) does not fit its size", header.bvQuantFactor);
		}

		const TileLayout layout = ComputeLayout(header);
		if (layout.End != tileData.size())
			return Error("the tile data is {} bytes but its counts need {}", tileData.size(), layout.End);

		for (int v = 0; v < header.vertCount; v++)
		{
			const auto vertex = ReadAt<std::array<float, 3>>(tileData, layout.Verts + static_cast<size_t>(v) * 12);
			if (!IsInRange(vertex.data(), 3))
				return Error("vertex {} is not finite or more than {} m from the origin", v, MaxCoordinate);
		}
		for (int v = 0; v < header.detailVertCount; v++)
		{
			const auto vertex = ReadAt<std::array<float, 3>>(tileData, layout.DetailVerts + static_cast<size_t>(v) * 12);
			if (!IsInRange(vertex.data(), 3))
				return Error("detail vertex {} is not finite or more than {} m from the origin", v, MaxCoordinate);
		}

		for (int p = 0; p < header.polyCount; p++)
		{
			const dtPoly poly = ReadAt<dtPoly>(tileData, layout.Polys + static_cast<size_t>(p) * sizeof(dtPoly));
			const bool offMesh = poly.getType() == DT_POLYTYPE_OFFMESH_CONNECTION;
			if (poly.getType() != DT_POLYTYPE_GROUND && !offMesh)
				return Error("polygon {} has unknown type {}", p, poly.getType());
			if (offMesh != (p >= header.offMeshBase))
				return Error("polygon {} is {} where the tile expects {}", p, offMesh ? "an off-mesh connection" : "a ground polygon", offMesh ? "a ground polygon" : "an off-mesh connection");
			if (offMesh ? poly.vertCount != 2 : (poly.vertCount < 3 || poly.vertCount > DT_VERTS_PER_POLYGON))
				return Error("polygon {} has {} vertices", p, poly.vertCount);
			for (int j = 0; j < poly.vertCount; j++)
			{
				if (poly.verts[j] >= header.vertCount)
					return Error("polygon {} uses vertex {} of {}", p, poly.verts[j], header.vertCount);
				const unsigned short neighbour = poly.neis[j];
				if (!offMesh && neighbour != 0 && (neighbour & DT_EXT_LINK) == 0 && neighbour - 1 >= header.polyCount)
					return Error("polygon {} has neighbour {} of {}", p, neighbour - 1, header.polyCount);
			}
			if (offMesh)
				continue;
			const dtPolyDetail detail = ReadAt<dtPolyDetail>(tileData, layout.DetailMeshes + static_cast<size_t>(p) * sizeof(dtPolyDetail));
			if (static_cast<uint64_t>(detail.vertBase) + detail.vertCount > static_cast<uint64_t>(header.detailVertCount) ||
				static_cast<uint64_t>(detail.triBase) + detail.triCount > static_cast<uint64_t>(header.detailTriCount))
				return Error("the detail mesh of polygon {} reaches past the detail arrays", p);
			// Detour's nearest-point search needs a triangle with an edge on the polygon's boundary.
			if (detail.triCount == 0)
				return Error("polygon {} has no detail triangles", p);
			bool boundary = false;
			for (unsigned int t = 0; t < detail.triCount; t++)
			{
				const size_t offset = layout.DetailTris + (static_cast<size_t>(detail.triBase) + t) * 4;
				for (size_t k = 0; k < 3; k++)
				{
					const uint8_t index = tileData[offset + k];
					if (index >= poly.vertCount + detail.vertCount)
						return Error("detail triangle {} of polygon {} uses vertex {} of {}", t, p, index, poly.vertCount + detail.vertCount);
				}
				boundary = boundary || (tileData[offset + 3] & AnyBoundaryEdge) != 0;
			}
			if (!boundary)
				return Error("polygon {} has no detail triangle on its boundary", p);
		}

		for (int n = 0; n < header.bvNodeCount; n++)
		{
			const dtBVNode node = ReadAt<dtBVNode>(tileData, layout.BvTree + static_cast<size_t>(n) * sizeof(dtBVNode));
			if (node.i >= 0 ? node.i >= header.polyCount : (node.i < -header.bvNodeCount || n + -node.i > header.bvNodeCount))
				return Error("bounding volume node {} points outside the tree ({})", n, node.i);
		}

		for (int c = 0; c < header.offMeshConCount; c++)
		{
			const dtOffMeshConnection connection = ReadAt<dtOffMeshConnection>(tileData, layout.OffMeshCons + static_cast<size_t>(c) * sizeof(dtOffMeshConnection));
			if (connection.poly < header.offMeshBase || connection.poly >= header.polyCount)
				return Error("off-mesh connection {} uses polygon {}", c, connection.poly);
			if (!IsFinite(connection.pos, 6) || !std::isfinite(connection.rad) || connection.rad < 0.0f)
				return Error("off-mesh connection {} has values that are not finite", c);
		}
		return {};
	}

	Result<Ref<NavMeshData>> NavMeshData::Create(std::vector<uint8_t> tileData, const NavMeshBakeSettings& settings)
	{
		if (tileData.size() > MaxFileSize)
			return Error("the navmesh is {} bytes (at most {})", tileData.size(), MaxFileSize);
		if (Result<void> valid = ValidateSettings(settings); valid.IsError())
			return Error(valid.GetError());
		if (Result<void> valid = ValidateNavMeshTile(tileData); valid.IsError())
			return Error(valid.GetError());
		Ref<NavMeshData> data = CreateRef<NavMeshData>();
		const dtMeshHeader header = ReadAt<dtMeshHeader>(tileData, 0);
		data->m_PolygonCount = static_cast<uint32_t>(header.offMeshBase);
		data->m_VertexCount = static_cast<uint32_t>(header.vertCount);
		data->m_BoundsMin = glm::vec3(header.bmin[0], header.bmin[1], header.bmin[2]);
		data->m_BoundsMax = glm::vec3(header.bmax[0], header.bmax[1], header.bmax[2]);
		data->m_TileData = std::move(tileData);
		data->m_Settings = settings;
		data->BuildEdgeLines();
		return data;
	}

	Result<Ref<NavMeshData>> NavMeshData::Deserialize(std::span<const uint8_t> bytes)
	{
		if (bytes.size() > MaxFileSize)
			return Error("the file is {} bytes (a navmesh is at most {})", bytes.size(), MaxFileSize);
		if (bytes.size() < FileHeaderSize)
			return Error("the file is {} bytes, shorter than a navmesh header ({} bytes)", bytes.size(), FileHeaderSize);
		if (std::memcmp(bytes.data(), FileMagic, sizeof(FileMagic)) != 0)
			return Error("not a navmesh file (it does not start with MPNAVMSH)");
		size_t offset = sizeof(FileMagic);
		const uint32_t version = ReadAt<uint32_t>(bytes, offset);
		offset += sizeof(uint32_t);
		if (version > FileVersion)
			return Error("the navmesh was baked by a newer engine (file version {}, this engine reads {})", version, FileVersion);
		if (version == 0)
			return Error("the navmesh has file version 0");
		float values[SettingsCount];
		std::memcpy(values, bytes.data() + offset, sizeof(values));
		offset += sizeof(values);
		if (!IsFinite(values, SettingsCount))
			return Error("the navmesh's bake settings are not finite");
		NavMeshBakeSettings settings;
		settings.AgentRadius = values[0];
		settings.AgentHeight = values[1];
		settings.MaxSlope = values[2];
		settings.StepHeight = values[3];
		settings.CellSize = values[4];
		settings.CellHeight = values[5];
		settings.MinRegionArea = values[6];
		const uint32_t tileSize = ReadAt<uint32_t>(bytes, offset);
		offset += sizeof(uint32_t);
		if (tileSize != bytes.size() - offset)
			return Error("the navmesh says its tile is {} bytes but the file holds {}", tileSize, bytes.size() - offset);
		return Create(std::vector<uint8_t>(bytes.begin() + static_cast<std::ptrdiff_t>(offset), bytes.end()), settings);
	}

	std::vector<uint8_t> NavMeshData::Serialize() const
	{
		std::vector<uint8_t> bytes(FileHeaderSize + m_TileData.size());
		uint8_t* out = bytes.data();
		std::memcpy(out, FileMagic, sizeof(FileMagic));
		out += sizeof(FileMagic);
		const uint32_t version = FileVersion;
		std::memcpy(out, &version, sizeof(version));
		out += sizeof(version);
		const float values[SettingsCount] = { m_Settings.AgentRadius, m_Settings.AgentHeight, m_Settings.MaxSlope, m_Settings.StepHeight, m_Settings.CellSize, m_Settings.CellHeight, m_Settings.MinRegionArea };
		std::memcpy(out, values, sizeof(values));
		out += sizeof(values);
		const auto size = static_cast<uint32_t>(m_TileData.size());
		std::memcpy(out, &size, sizeof(size));
		out += sizeof(size);
		if (!m_TileData.empty())
			std::memcpy(out, m_TileData.data(), m_TileData.size());
		return bytes;
	}

	void NavMeshData::BuildEdgeLines()
	{
		std::vector<glm::vec3>& lines = m_EdgeLines;
		lines.clear();
		if (m_TileData.size() < sizeof(dtMeshHeader))
			return;
		const std::span<const uint8_t> bytes(m_TileData);
		const dtMeshHeader header = ReadAt<dtMeshHeader>(bytes, 0);
		const TileLayout layout = ComputeLayout(header);
		auto vertex = [&](unsigned short index) {
			const auto v = ReadAt<std::array<float, 3>>(bytes, layout.Verts + static_cast<size_t>(index) * 12);
			return glm::vec3(v[0], v[1], v[2]);
		};
		for (int p = 0; p < header.offMeshBase; p++)
		{
			const dtPoly poly = ReadAt<dtPoly>(bytes, layout.Polys + static_cast<size_t>(p) * sizeof(dtPoly));
			for (int j = 0; j < poly.vertCount; j++)
			{
				// An edge shared with a polygon of this tile (neis = its index + 1) is drawn by the lower index.
				const unsigned short neighbour = poly.neis[j];
				if (neighbour != 0 && (neighbour & DT_EXT_LINK) == 0 && static_cast<int>(neighbour) - 1 < p)
					continue;
				lines.push_back(vertex(poly.verts[j]));
				lines.push_back(vertex(poly.verts[(j + 1) % poly.vertCount]));
			}
		}
		lines.shrink_to_fit();
	}

}
