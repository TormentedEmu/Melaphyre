#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <vector>

// A baked navigation mesh (Docs/Design/Navigation.md §3): the walkable area of a scene as one Detour tile,
// with the settings it was baked with. Stored as a .navmesh file next to the scene; every byte is checked
// before Detour sees it (Detour trusts its input).

namespace Melaphyre {

	// The agent a navmesh was baked for, and the voxel size.
	struct NavMeshBakeSettings
	{
		float AgentRadius = 0.5f;
		float AgentHeight = 2.0f;
		float MaxSlope = 45.0f; // degrees
		float StepHeight = 0.4f;
		float CellSize = 0.1667f;   // horizontal voxel size
		float CellHeight = 0.1f;    // vertical voxel size
		float MinRegionArea = 2.0f; // square metres

		bool operator==(const NavMeshBakeSettings&) const = default;
	};

	class NavMeshData : public Asset
	{
	public:
		MP_ASSET_TYPE(NavMesh)

		static constexpr uint32_t FileVersion = 1;
		static constexpr uint64_t MaxFileSize = 256ull * 1024 * 1024;

		// A validated navmesh from Detour tile data (as dtCreateNavMeshData makes it).
		static Result<Ref<NavMeshData>> Create(std::vector<uint8_t> tileData, const NavMeshBakeSettings& settings);
		// Reads a .navmesh file: header, settings and Detour tile data, each size and count checked.
		static Result<Ref<NavMeshData>> Deserialize(std::span<const uint8_t> bytes);
		std::vector<uint8_t> Serialize() const;

		const std::vector<uint8_t>& GetTileData() const { return m_TileData; }
		const NavMeshBakeSettings& GetSettings() const { return m_Settings; }
		uint32_t GetPolygonCount() const { return m_PolygonCount; }
		uint32_t GetVertexCount() const { return m_VertexCount; }
		glm::vec3 GetBoundsMin() const { return m_BoundsMin; }
		glm::vec3 GetBoundsMax() const { return m_BoundsMax; }

		// The walkable polygons' outlines in world space (debug drawing): pairs of points, one pair per edge
		// (an edge two polygons share once). Made with the navmesh, so drawing it every frame allocates nothing.
		const std::vector<glm::vec3>& GetEdgeLines() const { return m_EdgeLines; }
	private:
		void BuildEdgeLines();
	private:
		std::vector<uint8_t> m_TileData;
		std::vector<glm::vec3> m_EdgeLines;
		NavMeshBakeSettings m_Settings;
		uint32_t m_PolygonCount = 0;
		uint32_t m_VertexCount = 0;
		glm::vec3 m_BoundsMin = glm::vec3(0.0f);
		glm::vec3 m_BoundsMax = glm::vec3(0.0f);
	};

	// Checks Detour tile data the way dtNavMesh::addTile and the queries read it: the header, the exact size
	// of every array, and every index into another array. Errors say what is wrong.
	Result<void> ValidateNavMeshTile(std::span<const uint8_t> tileData);

}
