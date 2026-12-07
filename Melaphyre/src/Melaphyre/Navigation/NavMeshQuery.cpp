#include "mppch.h"
#include "NavMeshQuery.h"

#include "Melaphyre/Navigation/NavMeshData.h"

#include <DetourAlloc.h>
#include <DetourAssert.h>
#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>
#include <RecastAssert.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstring>

namespace Melaphyre {

	namespace {

		std::atomic<uint32_t> s_AssertFailures{ 0 };

		void OnAssertFailed(const char* expression, const char* file, int line)
		{
			s_AssertFailures.fetch_add(1, std::memory_order_relaxed);
			MP_CORE_ERROR("Navigation: assertion '{}' failed ({}:{})", expression ? expression : "", file ? file : "", line);
		}

	}

	uint32_t GetNavigationAssertFailureCount()
	{
		return s_AssertFailures.load(std::memory_order_relaxed);
	}

	void InstallNavigationAssertHandlers()
	{
#ifndef NDEBUG
		dtAssertFailSetCustom(&OnAssertFailed);
		rcAssertFailSetCustom(&OnAssertFailed);
#endif
	}

	Result<Scope<NavMeshQuery>> NavMeshQuery::Create(const NavMeshData& data)
	{
		const std::vector<uint8_t>& tile = data.GetTileData();
		if (Result<void> valid = ValidateNavMeshTile(tile); valid.IsError())
			return Error(valid.GetError());

		Scope<NavMeshQuery> query(new NavMeshQuery());
		query->m_NavMesh = dtAllocNavMesh();
		query->m_Query = dtAllocNavMeshQuery();
		if (query->m_NavMesh == nullptr || query->m_Query == nullptr)
			return Error("out of memory for the navmesh");
		// Detour keeps (and frees) its own copy of the tile.
		auto* copy = static_cast<unsigned char*>(dtAlloc(tile.size(), DT_ALLOC_PERM));
		if (copy == nullptr)
			return Error("out of memory for the navmesh");
		std::memcpy(copy, tile.data(), tile.size());
		const dtStatus status = query->m_NavMesh->init(copy, static_cast<int>(tile.size()), DT_TILE_FREE_DATA);
		if (dtStatusFailed(status))
		{
			dtFree(copy);
			return Error("Detour refused the navmesh (status 0x{:x})", status);
		}
		if (dtStatusFailed(query->m_Query->init(query->m_NavMesh, MaxSearchNodes)))
			return Error("the navmesh query could not be created");
		query->m_Filter = CreateScope<dtQueryFilter>();
		query->m_Filter->setIncludeFlags(0xFFFF);
		query->m_Filter->setExcludeFlags(0);
		const NavMeshBakeSettings& settings = data.GetSettings();
		query->m_TileSize = data.GetBoundsMax() - data.GetBoundsMin();
		query->m_SearchExtents = query->ClampExtents(glm::vec3(std::max(0.5f, settings.AgentRadius * 2.0f), std::max(1.0f, settings.AgentHeight), std::max(0.5f, settings.AgentRadius * 2.0f)));
		return query;
	}

	bool NavMeshQuery::IsUsablePoint(const glm::vec3& point)
	{
		for (int axis = 0; axis < 3; axis++)
		{
			if (!std::isfinite(point[axis]) || std::abs(point[axis]) > MaxCoordinate)
				return false;
		}
		return true;
	}

	glm::vec3 NavMeshQuery::ClampExtents(const glm::vec3& extents) const
	{
		return glm::vec3(std::min(extents.x, m_TileSize.x * MaxSearchTiles), std::min(extents.y, MaxCoordinate), std::min(extents.z, m_TileSize.z * MaxSearchTiles));
	}

	NavMeshQuery::~NavMeshQuery()
	{
		dtFreeNavMeshQuery(m_Query);
		dtFreeNavMesh(m_NavMesh);
	}

	std::optional<NavMeshPath> NavMeshQuery::FindPath(const glm::vec3& from, const glm::vec3& to) const
	{
		if (!IsUsablePoint(from) || !IsUsablePoint(to))
			return std::nullopt;
		const float extents[3] = { m_SearchExtents.x, m_SearchExtents.y, m_SearchExtents.z };
		dtPolyRef startRef = 0;
		dtPolyRef endRef = 0;
		float start[3];
		float end[3];
		if (dtStatusFailed(m_Query->findNearestPoly(&from.x, extents, m_Filter.get(), &startRef, start)) || startRef == 0)
			return std::nullopt;
		if (dtStatusFailed(m_Query->findNearestPoly(&to.x, extents, m_Filter.get(), &endRef, end)) || endRef == 0)
			return std::nullopt;
		std::vector<dtPolyRef> polygons(MaxPathPolygons);
		int polygonCount = 0;
		const dtStatus status = m_Query->findPath(startRef, endRef, start, end, m_Filter.get(), polygons.data(), &polygonCount, MaxPathPolygons);
		if (dtStatusFailed(status) || polygonCount == 0)
			return std::nullopt;
		NavMeshPath path;
		path.Complete = polygons[static_cast<size_t>(polygonCount) - 1] == endRef && !dtStatusDetail(status, DT_PARTIAL_RESULT);
		// A partial path ends at the reachable point nearest the end.
		float target[3];
		dtVcopy(target, end);
		if (!path.Complete)
			m_Query->closestPointOnPoly(polygons[static_cast<size_t>(polygonCount) - 1], end, target, nullptr);
		std::vector<float> corners(static_cast<size_t>(MaxPathPolygons) * 3);
		int cornerCount = 0;
		if (dtStatusFailed(m_Query->findStraightPath(start, target, polygons.data(), polygonCount, corners.data(), nullptr, nullptr, &cornerCount, MaxPathPolygons)) || cornerCount == 0)
			return std::nullopt;
		for (int i = 0; i < cornerCount; i++)
			path.Points.emplace_back(corners[static_cast<size_t>(i) * 3], corners[static_cast<size_t>(i) * 3 + 1], corners[static_cast<size_t>(i) * 3 + 2]);
		return path;
	}

	std::optional<NavMeshRaycastHit> NavMeshQuery::Raycast(const glm::vec3& from, const glm::vec3& to) const
	{
		if (!IsUsablePoint(from) || !IsUsablePoint(to))
			return std::nullopt;
		const float extents[3] = { m_SearchExtents.x, m_SearchExtents.y, m_SearchExtents.z };
		dtPolyRef startRef = 0;
		float start[3];
		if (dtStatusFailed(m_Query->findNearestPoly(&from.x, extents, m_Filter.get(), &startRef, start)) || startRef == 0)
			return std::nullopt;
		float t = 0.0f;
		float normal[3] = { 0.0f, 0.0f, 0.0f };
		dtPolyRef visited[MaxPathPolygons];
		int visitedCount = 0;
		if (dtStatusFailed(m_Query->raycast(startRef, start, &to.x, m_Filter.get(), &t, normal, visited, &visitedCount, MaxPathPolygons)))
			return std::nullopt;
		NavMeshRaycastHit hit;
		const glm::vec3 begin(start[0], start[1], start[2]);
		hit.Hit = t <= 1.0f;
		const float fraction = hit.Hit ? t : 1.0f;
		hit.Position = begin + (to - begin) * fraction;
		// The ray is 2D on the surface: lift the point onto the last polygon it crossed.
		if (visitedCount > 0)
		{
			float height = hit.Position.y;
			if (dtStatusSucceed(m_Query->getPolyHeight(visited[visitedCount - 1], &hit.Position.x, &height)))
				hit.Position.y = height;
		}
		if (hit.Hit)
			hit.Normal = glm::vec3(normal[0], normal[1], normal[2]);
		hit.Distance = glm::distance(begin, hit.Position);
		return hit;
	}

	std::optional<glm::vec3> NavMeshQuery::SamplePosition(const glm::vec3& position, float maxDistance) const
	{
		if (!(maxDistance > 0.0f) || !IsUsablePoint(position))
			return std::nullopt;
		const glm::vec3 box = ClampExtents(glm::vec3(maxDistance));
		const float extents[3] = { box.x, box.y, box.z };
		dtPolyRef ref = 0;
		float nearest[3];
		if (dtStatusFailed(m_Query->findNearestPoly(&position.x, extents, m_Filter.get(), &ref, nearest)) || ref == 0)
			return std::nullopt;
		const glm::vec3 point(nearest[0], nearest[1], nearest[2]);
		if (glm::distance(point, position) > maxDistance)
			return std::nullopt;
		return point;
	}

}
