#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <optional>
#include <vector>

class dtNavMesh;
class dtNavMeshQuery;
class dtQueryFilter;

// Queries on a baked navmesh (Docs/Design/Navigation.md §4): paths, rays along the walkable surface and the
// nearest walkable point. Detour stays private to the Navigation module (its types appear here only as
// forward declarations for the NavigationSystem). Main thread.

namespace Melaphyre {

	class NavMeshData;

	struct NavMeshRaycastHit
	{
		bool Hit = false;                    // false: the ray reached its end on the navmesh
		glm::vec3 Position = glm::vec3(0.0f); // where it stopped (the end when nothing was hit)
		glm::vec3 Normal = glm::vec3(0.0f);   // the wall's normal (horizontal), zero without a hit
		float Distance = 0.0f;                // from the start to Position
	};

	struct NavMeshPath
	{
		std::vector<glm::vec3> Points; // the corners from start to end, both included
		bool Complete = false;         // false: the end is not reachable; the path ends as close as it gets
	};

	class NavMeshQuery
	{
	public:
		static constexpr int MaxPathPolygons = 512;
		static constexpr int MaxSearchNodes = 4096;
		// Points farther from the origin are refused (Detour's tile arithmetic must stay finite).
		static constexpr float MaxCoordinate = 1.0e6f;
		// Search boxes reach at most this many navmesh widths (Detour loops over every tile cell a box touches).
		static constexpr float MaxSearchTiles = 32.0f;

		// Detour objects for the data (validated again: Detour trusts its input).
		static Result<Scope<NavMeshQuery>> Create(const NavMeshData& data);
		~NavMeshQuery();

		NavMeshQuery(const NavMeshQuery&) = delete;
		NavMeshQuery& operator=(const NavMeshQuery&) = delete;

		// A path between the navmesh points nearest `from` and `to`; std::nullopt when either is off the
		// navmesh (more than the search box away) or no polygon connects them at all.
		std::optional<NavMeshPath> FindPath(const glm::vec3& from, const glm::vec3& to) const;
		// Walks from `from` towards `to` along the surface and stops at the first wall.
		std::optional<NavMeshRaycastHit> Raycast(const glm::vec3& from, const glm::vec3& to) const;
		// The navmesh point nearest `position`, if one is within `maxDistance`.
		std::optional<glm::vec3> SamplePosition(const glm::vec3& position, float maxDistance) const;

		// The search box (half extents) for points that should be on the navmesh: the baked agent's size.
		glm::vec3 GetSearchExtents() const { return m_SearchExtents; }
		// Whether Detour may be asked about the point: finite and within MaxCoordinate.
		static bool IsUsablePoint(const glm::vec3& point);
		// The half extents limited to MaxSearchTiles navmesh widths along x and z.
		glm::vec3 ClampExtents(const glm::vec3& extents) const;

		dtNavMesh* GetNavMesh() const { return m_NavMesh; }
		dtNavMeshQuery* GetQuery() const { return m_Query; }
		const dtQueryFilter& GetFilter() const { return *m_Filter; }
	private:
		NavMeshQuery() = default;
	private:
		dtNavMesh* m_NavMesh = nullptr;
		dtNavMeshQuery* m_Query = nullptr;
		Scope<dtQueryFilter> m_Filter;
		glm::vec3 m_SearchExtents = glm::vec3(2.0f, 4.0f, 2.0f);
		glm::vec3 m_TileSize = glm::vec3(1.0f);
	};

	// Recast and Detour assertions that failed since start (logged as errors; tests require none).
	uint32_t GetNavigationAssertFailureCount();
	// Routes Recast and Detour assertions to the log (Engine::Initialize; idempotent).
	void InstallNavigationAssertHandlers();

}
