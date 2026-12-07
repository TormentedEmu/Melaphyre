#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Navigation/NavMeshBuilder.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Navigation/NavMeshQuery.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <DetourNavMesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

// Navigation (Docs/Design/Navigation.md): baking from colliders, the .navmesh reader against malformed input,
// queries, and agents walking with Detour's crowd in deterministic 1/60 s frames.

using namespace Melaphyre;

namespace {

	constexpr float Frame = 1.0f / 60.0f;

	Entity AddBox(Scene& scene, const char* name, const glm::vec3& position, const glm::vec3& size, uint64_t id)
	{
		Entity entity = scene.CreateEntityWithUUID(UUID(id), name);
		entity.GetTransform().Translation = position;
		entity.AddComponent<BoxColliderComponent>().Size = size;
		return entity;
	}

	// A 20 x 20 m floor at y = 0 with a 1 x 2 x 10 m wall across x = 0 (from z = -5 to 5), and a surface.
	Entity MakeLevel(Scene& scene)
	{
		AddBox(scene, "Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 9001);
		AddBox(scene, "Wall", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f, 2.0f, 10.0f), 9002);
		Entity surface = scene.CreateEntityWithUUID(UUID(9000), "Level");
		surface.AddComponent<NavMeshSurfaceComponent>();
		return surface;
	}

	Ref<NavMeshData> Bake(Entity surface)
	{
		const NavMeshInputGeometry geometry = CollectNavMeshGeometry(surface, {});
		Result<Ref<NavMeshData>> baked = BakeNavMesh(geometry, MakeNavMeshBakeSettings(surface.GetComponent<NavMeshSurfaceComponent>()));
		REQUIRE_MESSAGE(baked.IsOk(), (baked.IsError() ? baked.GetError() : std::string()));
		return *baked;
	}

	// Bakes the surface into a memory asset and assigns it; removes the asset at the end of the scope.
	struct BakedSurface
	{
		AssetHandle Handle = 0;
		Ref<NavMeshData> Data;

		explicit BakedSurface(Entity surface)
		{
			Data = Bake(surface);
			Handle = AssetManager::AddMemoryAsset(Data);
			surface.GetComponent<NavMeshSurfaceComponent>().NavMeshData = Handle;
		}
		~BakedSurface() { AssetManager::GetActive().RemoveMemoryAsset(Handle); }

		BakedSurface(const BakedSurface&) = delete;
		BakedSurface& operator=(const BakedSurface&) = delete;
	};

	Entity AddAgent(Scene& scene, const char* name, const glm::vec3& position, uint64_t id)
	{
		Entity agent = scene.CreateEntityWithUUID(UUID(id), name);
		agent.GetTransform().Translation = position;
		agent.AddComponent<NavMeshAgentComponent>();
		return agent;
	}

	void Step(Scene& scene, int frames)
	{
		for (int i = 0; i < frames; i++)
			scene.OnUpdateRuntime(Frame);
	}

	glm::vec3 Position(Scene& scene, Entity entity)
	{
		return glm::vec3(scene.GetWorldTransform(entity)[3]);
	}

	// Steps until the agent arrives (no path left), at most `frames` frames; returns the frames taken.
	int WalkUntilArrived(Scene& scene, Entity agent, int frames)
	{
		for (int i = 1; i <= frames; i++)
		{
			scene.OnUpdateRuntime(Frame);
			if (!agent.GetComponent<NavMeshAgentComponent>().HasPath)
				return i;
		}
		return frames + 1;
	}

	std::string DeserializeError(const std::vector<uint8_t>& bytes)
	{
		Result<Ref<NavMeshData>> data = NavMeshData::Deserialize(bytes);
		return data.IsError() ? data.GetError() : std::string();
	}

	bool Contains(const std::string& text, std::string_view fragment)
	{
		return text.find(fragment) != std::string::npos;
	}

	// The offset of the Detour tile in a .navmesh file (after magic, version, 7 settings and the size).
	constexpr size_t TileOffset = 8 + 4 + 7 * 4 + 4;

	template<typename T>
	void Patch(std::vector<uint8_t>& bytes, size_t offset, const T& value)
	{
		std::memcpy(bytes.data() + offset, &value, sizeof(T));
	}

}

TEST_SUITE("Navigation")
{
	TEST_CASE("Navigation: a surface bakes static floors and leaves out walls, triggers and moving bodies")
	{
		Scene scene("Bake");
		Entity surface = MakeLevel(scene);
		// None of these may bake: a trigger, a dynamic box and an agent's own collider.
		Entity trigger = AddBox(scene, "Trigger", glm::vec3(5.0f, 0.5f, 5.0f), glm::vec3(2.0f, 1.0f, 2.0f), 9003);
		trigger.GetComponent<BoxColliderComponent>().IsTrigger = true;
		AddBox(scene, "Crate", glm::vec3(-5.0f, 0.5f, 5.0f), glm::vec3(2.0f, 1.0f, 2.0f), 9004).AddComponent<RigidbodyComponent>();
		const NavMeshInputGeometry geometry = CollectNavMeshGeometry(surface, {});
		CHECK(geometry.SourceCount == 2);
		CHECK(geometry.Indices.size() == 2 * 12 * 3);

		Ref<NavMeshData> data = Bake(surface);
		CHECK(data->GetPolygonCount() > 0);
		CHECK(data->GetBoundsMin().x == doctest::Approx(-10.0f).epsilon(0.05));
		CHECK(data->GetBoundsMax().x == doctest::Approx(10.0f).epsilon(0.05));
		CHECK(data->GetSettings().AgentRadius == 0.5f);
		CHECK(data->GetSettings().CellSize == doctest::Approx(0.5f / 3.0f));
		// The outline: each edge once, also the ones two polygons share.
		const std::vector<glm::vec3>& edges = data->GetEdgeLines();
		REQUIRE_FALSE(edges.empty());
		CHECK(edges.size() % 2 == 0);
		std::vector<std::array<float, 6>> segments;
		for (size_t i = 0; i + 1 < edges.size(); i += 2)
		{
			std::array<float, 3> a = { edges[i].x, edges[i].y, edges[i].z };
			std::array<float, 3> b = { edges[i + 1].x, edges[i + 1].y, edges[i + 1].z };
			if (b < a)
				std::swap(a, b);
			segments.push_back({ a[0], a[1], a[2], b[0], b[1], b[2] });
		}
		std::sort(segments.begin(), segments.end());
		CHECK(std::adjacent_find(segments.begin(), segments.end()) == segments.end());
		CHECK(&data->GetEdgeLines() == &edges);

		Result<Scope<NavMeshQuery>> query = NavMeshQuery::Create(*data);
		REQUIRE(query.IsOk());
		// The floor is walkable (the crate and the trigger do not cut holes), the wall is not passable.
		CHECK((*query)->SamplePosition(glm::vec3(5.0f, 0.0f, 5.0f), 0.5f).has_value());
		CHECK((*query)->SamplePosition(glm::vec3(-5.0f, 0.0f, 5.0f), 0.5f).has_value());
		const std::optional<NavMeshPath> path = (*query)->FindPath(glm::vec3(-4.0f, 0.0f, 0.0f), glm::vec3(4.0f, 0.0f, 0.0f));
		REQUIRE(path.has_value());
		CHECK(path->Complete);
		REQUIRE(path->Points.size() >= 3);
		float length = 0.0f;
		for (size_t i = 1; i < path->Points.size(); i++)
			length += glm::distance(path->Points[i - 1], path->Points[i]);
		// Around the wall's end (z = +-5.5 with the agent's radius): much longer than the straight 8 m.
		CHECK(length > 13.0f);
		const std::optional<NavMeshRaycastHit> ray = (*query)->Raycast(glm::vec3(-4.0f, 0.0f, 0.0f), glm::vec3(4.0f, 0.0f, 0.0f));
		REQUIRE(ray.has_value());
		CHECK(ray->Hit);
		CHECK(ray->Position.x == doctest::Approx(-1.0f).epsilon(0.1));
		CHECK(ray->Normal.x < -0.9f);
		const std::optional<NavMeshRaycastHit> clear = (*query)->Raycast(glm::vec3(-4.0f, 0.0f, 7.0f), glm::vec3(4.0f, 0.0f, 7.0f));
		REQUIRE(clear.has_value());
		CHECK_FALSE(clear->Hit);
		CHECK(clear->Distance == doctest::Approx(8.0f).epsilon(0.01));
		// Off the navmesh: nothing.
		CHECK_FALSE((*query)->SamplePosition(glm::vec3(50.0f, 0.0f, 0.0f), 2.0f).has_value());
		// Far or huge queries stay cheap: points beyond the coordinate limit are refused and search boxes are
		// limited to a few navmesh widths (Detour loops over every tile cell a box touches).
		CHECK_FALSE((*query)->SamplePosition(glm::vec3(1.0e30f, 0.0f, 0.0f), 2.0f).has_value());
		CHECK((*query)->SamplePosition(glm::vec3(5.0f, 0.0f, 5.0f), 1.0e9f).has_value());
		CHECK_FALSE((*query)->FindPath(glm::vec3(-4.0f, 0.0f, 0.0f), glm::vec3(std::numeric_limits<float>::infinity(), 0.0f, 0.0f)).has_value());
		CHECK_FALSE((*query)->Raycast(glm::vec3(-4.0f, 0.0f, 0.0f), glm::vec3(1.0e30f, 0.0f, 0.0f)).has_value());
		CHECK_FALSE((*query)->FindPath(glm::vec3(50.0f, 0.0f, 0.0f), glm::vec3(4.0f, 0.0f, 0.0f)).has_value());

		// Steep slopes are not walkable; nothing to bake is an error that says so.
		Scene ramp("Ramp");
		Entity steep = AddBox(ramp, "Steep", glm::vec3(0.0f), glm::vec3(10.0f, 0.2f, 10.0f), 9100);
		steep.GetTransform().SetRotationEuler(glm::vec3(0.0f, 0.0f, 60.0f));
		Entity rampSurface = ramp.CreateEntityWithUUID(UUID(9101), "Surface");
		rampSurface.AddComponent<NavMeshSurfaceComponent>();
		Result<Ref<NavMeshData>> none = BakeNavMesh(CollectNavMeshGeometry(rampSurface, {}), MakeNavMeshBakeSettings(rampSurface.GetComponent<NavMeshSurfaceComponent>()));
		CHECK(none.IsError());
		Scene empty("Empty");
		Entity emptySurface = empty.CreateEntityWithUUID(UUID(9102), "Surface");
		emptySurface.AddComponent<NavMeshSurfaceComponent>();
		CHECK(Contains(BakeNavMesh(CollectNavMeshGeometry(emptySurface, {}), MakeNavMeshBakeSettings(emptySurface.GetComponent<NavMeshSurfaceComponent>())).GetError(), "no geometry to bake"));
		// A voxel size below the minimum.
		NavMeshSurfaceComponent& fine = surface.GetComponent<NavMeshSurfaceComponent>();
		fine.VoxelSize = 0.005f;
		CHECK(Contains(BakeNavMesh(CollectNavMeshGeometry(surface, {}), MakeNavMeshBakeSettings(fine)).GetError(), "must be at least 0.01"));
	}

	TEST_CASE("Navigation: bakes too wide, too tall or with too large an agent for the voxel size are refused with the reason (regression)")
	{
		const auto bakeError = [](Entity surface) {
			Result<Ref<NavMeshData>> baked = BakeNavMesh(CollectNavMeshGeometry(surface, {}), MakeNavMeshBakeSettings(surface.GetComponent<NavMeshSurfaceComponent>()));
			return baked.IsError() ? baked.GetError() : std::string();
		};
		// 400 m at 0.1 m voxels: 4000 voxels across (the legal voxel size used to be refused first).
		Scene wide("Wide");
		AddBox(wide, "Field", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(400.0f, 1.0f, 10.0f), 9150);
		Entity wideSurface = wide.CreateEntityWithUUID(UUID(9151), "Surface");
		wideSurface.AddComponent<NavMeshSurfaceComponent>().VoxelSize = 0.1f;
		CHECK(Contains(bakeError(wideSurface), "the geometry spans 4000 x 100 voxels (at most 2048 per side)"));
		// The same field at 0.25 m voxels bakes.
		wideSurface.GetComponent<NavMeshSurfaceComponent>().VoxelSize = 0.25f;
		CHECK(bakeError(wideSurface).empty());

		// 500 m high at 0.05 m voxel height: past Recast's 8191 span heights (it used to flatten the top).
		Scene tall("Tall");
		AddBox(tall, "Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(10.0f, 1.0f, 10.0f), 9160);
		AddBox(tall, "Roof", glm::vec3(0.0f, 500.0f, 0.0f), glm::vec3(10.0f, 1.0f, 10.0f), 9161);
		Entity tallSurface = tall.CreateEntityWithUUID(UUID(9162), "Surface");
		tallSurface.AddComponent<NavMeshSurfaceComponent>().VoxelSize = 0.1f;
		CHECK(Contains(bakeError(tallSurface), "voxels high (at most 8191"));
		tallSurface.GetComponent<NavMeshSurfaceComponent>().VoxelSize = 0.2f;
		CHECK(bakeError(tallSurface).empty());

		// A 30 m tall agent at 0.05 m voxel height: 600 voxels.
		Scene giant("Giant");
		AddBox(giant, "Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(10.0f, 1.0f, 10.0f), 9170);
		Entity giantSurface = giant.CreateEntityWithUUID(UUID(9171), "Surface");
		NavMeshSurfaceComponent& giantSettings = giantSurface.AddComponent<NavMeshSurfaceComponent>();
		giantSettings.VoxelSize = 0.1f;
		giantSettings.AgentHeight = 30.0f;
		CHECK(Contains(bakeError(giantSurface), "the agent is too large for the voxel size"));

		// Settings past every limit (BakeNavMesh's own callers) and bounds past the float range are refused
		// before any cast to int.
		NavMeshBakeSettings huge = MakeNavMeshBakeSettings(giantSettings);
		huge.AgentHeight = 1.0e30f;
		CHECK(Contains(BakeNavMesh(CollectNavMeshGeometry(giantSurface, {}), huge).GetError(), "the agent is too large"));
		NavMeshInputGeometry far;
		far.Vertices = { glm::vec3(-3.0e38f, 0.0f, 0.0f), glm::vec3(3.0e38f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f) };
		far.Indices = { 0, 1, 2 };
		CHECK(Contains(BakeNavMesh(far, MakeNavMeshBakeSettings(wideSurface.GetComponent<NavMeshSurfaceComponent>())).GetError(), "bounds are not finite"));
		far.Vertices[0] = glm::vec3(-1.0e30f, 0.0f, 0.0f);
		far.Vertices[1] = glm::vec3(1.0e30f, 0.0f, 0.0f);
		CHECK(Contains(BakeNavMesh(far, MakeNavMeshBakeSettings(wideSurface.GetComponent<NavMeshSurfaceComponent>())).GetError(), "voxels (at most 2048 per side)"));
		far.Vertices[0] = glm::vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
		CHECK(Contains(BakeNavMesh(far, MakeNavMeshBakeSettings(wideSurface.GetComponent<NavMeshSurfaceComponent>())).GetError(), "points that are not finite"));
		far.Vertices[0] = glm::vec3(0.0f);
		far.Indices[2] = 7;
		CHECK(Contains(BakeNavMesh(far, MakeNavMeshBakeSettings(wideSurface.GetComponent<NavMeshSurfaceComponent>())).GetError(), "triangle index past its 3 points"));

		// A collider whose transform is not finite is left out with a warning (its triangles would poison the
		// bounds).
		Entity broken = AddBox(giant, "Broken", glm::vec3(std::numeric_limits<float>::infinity(), 0.0f, 0.0f), glm::vec3(1.0f), 9172);
		giant.UpdateWorldTransforms();
		const NavMeshInputGeometry geometry = CollectNavMeshGeometry(giantSurface, {});
		CHECK(geometry.SourceCount == 1);
		REQUIRE(geometry.Warnings.size() == 1);
		CHECK(Contains(geometry.Warnings[0], "'Broken': its collider's position, rotation or size is not finite"));
		broken.GetTransform().Translation = glm::vec3(0.0f);
	}

	TEST_CASE("Navigation: navmesh files round-trip and malformed or truncated files are refused")
	{
		Scene scene("Files");
		Ref<NavMeshData> data = Bake(MakeLevel(scene));
		const std::vector<uint8_t> bytes = data->Serialize();
		Result<Ref<NavMeshData>> loaded = NavMeshData::Deserialize(bytes);
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsError() ? loaded.GetError() : std::string()));
		CHECK((*loaded)->GetTileData() == data->GetTileData());
		CHECK((*loaded)->GetSettings() == data->GetSettings());
		CHECK((*loaded)->Serialize() == bytes);

		// Every truncation fails cleanly.
		for (size_t size = 0; size < bytes.size(); size += (size < 256 ? 1 : 97))
		{
			INFO("size " << size);
			CHECK_FALSE(DeserializeError(std::vector<uint8_t>(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size))).empty());
		}
		std::vector<uint8_t> longer = bytes;
		longer.push_back(0);
		CHECK(Contains(DeserializeError(longer), "the file holds"));

		std::vector<uint8_t> magic = bytes;
		magic[0] = 'X';
		CHECK(Contains(DeserializeError(magic), "not a navmesh file"));
		std::vector<uint8_t> newer = bytes;
		Patch(newer, 8, uint32_t(2));
		CHECK(Contains(DeserializeError(newer), "newer engine"));
		std::vector<uint8_t> settings = bytes;
		Patch(settings, 12, std::nanf(""));
		CHECK(Contains(DeserializeError(settings), "not finite"));
		// A huge agent would make every query box huge: settings must be within the surface's ranges.
		std::vector<uint8_t> radius = bytes;
		Patch(radius, 12, 1.0e6f);
		CHECK(Contains(DeserializeError(radius), "AgentRadius"));

		// Detour's header and arrays: each count and index is checked before Detour reads it.
		dtMeshHeader header;
		std::memcpy(&header, bytes.data() + TileOffset, sizeof(header));
		auto withHeader = [&](auto change) {
			std::vector<uint8_t> copy = bytes;
			dtMeshHeader changed = header;
			change(changed);
			Patch(copy, TileOffset, changed);
			return DeserializeError(copy);
		};
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.magic = 0; }), "wrong magic"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.version = 99; }), "Detour version 99"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.polyCount += 1; }), "start at polygon"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.offMeshConCount = 1; }), "off-mesh connections"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.bmax[0] = h.bmin[0] + 0.1f; }), "the tile is"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.bmax[2] = 5.0e5f; }), "the tile is"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.bmin[1] = -5.0e6f; }), "from the origin"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.bvQuantFactor = 1.0e6f; }), "bounding volume scale"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.detailMeshCount -= 1; }), "detail meshes"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.polyCount = -1; }), "polygon count (-1)"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.vertCount += 1; }), "counts need"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.vertCount = 0x7FFFFFFF; }), "vertex count"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.maxLinkCount = 0; }), "link storage"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.bvNodeCount = h.polyCount * 2 + 1; }), "bounding volume nodes"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.bmin[0] = h.bmax[0] + 1.0f; }), "inverted"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.bvQuantFactor = 0.0f; }), "bounding volume scale"));
		CHECK(Contains(withHeader([](dtMeshHeader& h) { h.x = 3; }), "one tile at (0, 0, 0)"));

		// Array contents: a polygon vertex, a neighbour, a detail mesh and a bounding volume node out of range.
		const size_t polys = TileOffset + ((sizeof(dtMeshHeader) + 3) & ~size_t(3)) + ((sizeof(float) * 3 * static_cast<size_t>(header.vertCount) + 3) & ~size_t(3));
		std::vector<uint8_t> vertex = bytes;
		dtPoly poly;
		std::memcpy(&poly, vertex.data() + polys, sizeof(poly));
		dtPoly badVertex = poly;
		badVertex.verts[0] = static_cast<unsigned short>(header.vertCount);
		Patch(vertex, polys, badVertex);
		CHECK(Contains(DeserializeError(vertex), "polygon 0 uses vertex"));
		std::vector<uint8_t> neighbour = bytes;
		dtPoly badNeighbour = poly;
		badNeighbour.neis[0] = static_cast<unsigned short>(header.polyCount + 1);
		Patch(neighbour, polys, badNeighbour);
		CHECK(Contains(DeserializeError(neighbour), "has neighbour"));
		std::vector<uint8_t> type = bytes;
		dtPoly offMesh = poly;
		offMesh.setType(DT_POLYTYPE_OFFMESH_CONNECTION);
		Patch(type, polys, offMesh);
		CHECK(Contains(DeserializeError(type), "off-mesh connection"));
		const size_t links = polys + ((sizeof(dtPoly) * static_cast<size_t>(header.polyCount) + 3) & ~size_t(3));
		const size_t details = links + ((sizeof(dtLink) * static_cast<size_t>(header.maxLinkCount) + 3) & ~size_t(3));
		std::vector<uint8_t> detail = bytes;
		dtPolyDetail polyDetail;
		std::memcpy(&polyDetail, detail.data() + details, sizeof(polyDetail));
		const dtPolyDetail goodDetail = polyDetail;
		polyDetail.triBase = static_cast<unsigned int>(header.detailTriCount);
		Patch(detail, details, polyDetail);
		CHECK(Contains(DeserializeError(detail), "reaches past the detail arrays"));
		// Detour's nearest-point search reads a boundary edge of some detail triangle (a null pointer otherwise).
		std::vector<uint8_t> noTriangles = bytes;
		dtPolyDetail empty = goodDetail;
		empty.triCount = 0;
		Patch(noTriangles, details, empty);
		CHECK(Contains(DeserializeError(noTriangles), "has no detail triangles"));
		const size_t detailVerts = details + ((sizeof(dtPolyDetail) * static_cast<size_t>(header.detailMeshCount) + 3) & ~size_t(3));
		const size_t detailTris = detailVerts + ((sizeof(float) * 3 * static_cast<size_t>(header.detailVertCount) + 3) & ~size_t(3));
		std::vector<uint8_t> interior = bytes;
		for (unsigned int t = 0; t < goodDetail.triCount; t++)
			interior[detailTris + (static_cast<size_t>(goodDetail.triBase) + t) * 4 + 3] = 0;
		CHECK(Contains(DeserializeError(interior), "no detail triangle on its boundary"));
		const size_t bvTree = bytes.size() - sizeof(dtBVNode) * static_cast<size_t>(header.bvNodeCount) - sizeof(dtOffMeshConnection) * static_cast<size_t>(header.offMeshConCount);
		REQUIRE(header.bvNodeCount > 0);
		std::vector<uint8_t> bv = bytes;
		dtBVNode node;
		std::memcpy(&node, bv.data() + bvTree, sizeof(node));
		node.i = -(header.bvNodeCount + 5);
		Patch(bv, bvTree, node);
		CHECK(Contains(DeserializeError(bv), "bounding volume node 0 points outside"));
		std::vector<uint8_t> nonFinite = bytes;
		Patch(nonFinite, TileOffset + ((sizeof(dtMeshHeader) + 3) & ~size_t(3)), std::numeric_limits<float>::infinity());
		CHECK(Contains(DeserializeError(nonFinite), "vertex 0 is not finite"));
		std::vector<uint8_t> huge = bytes;
		Patch(huge, TileOffset + ((sizeof(dtMeshHeader) + 3) & ~size_t(3)), 1.0e30f);
		CHECK(Contains(DeserializeError(huge), "more than"));

		// Flipped bytes anywhere: refused, or accepted and then safe to query (fixed seed: deterministic).
		uint32_t seed = 12345;
		int accepted = 0;
		for (int round = 0; round < 300; round++)
		{
			std::vector<uint8_t> flipped = bytes;
			for (int flip = 0; flip < 4; flip++)
			{
				seed = seed * 1664525u + 1013904223u;
				const size_t index = TileOffset + (seed >> 8) % (bytes.size() - TileOffset);
				flipped[index] ^= static_cast<uint8_t>(1u << ((seed >> 4) & 7u));
			}
			Result<Ref<NavMeshData>> fuzzed = NavMeshData::Deserialize(flipped);
			if (fuzzed.IsError())
				continue;
			Result<Scope<NavMeshQuery>> query = NavMeshQuery::Create(**fuzzed);
			if (query.IsError())
				continue;
			accepted++;
			(*query)->FindPath(glm::vec3(-4.0f, 0.0f, 0.0f), glm::vec3(4.0f, 0.0f, 0.0f));
			(*query)->Raycast(glm::vec3(-4.0f, 0.0f, 7.0f), glm::vec3(4.0f, 0.0f, 7.0f));
			(*query)->SamplePosition(glm::vec3(5.0f, 0.0f, 5.0f), 1.0f);
		}
		CHECK(accepted > 0); // some flips only move vertices or change flags
		CHECK(GetNavigationAssertFailureCount() == 0);
	}

	TEST_CASE("Navigation: an agent walks to its destination around a wall and stops there")
	{
		Scene scene("Walk");
		Entity surface = MakeLevel(scene);
		BakedSurface baked(surface);
		Entity agent = AddAgent(scene, "Walker", glm::vec3(-4.0f, 0.0f, 0.0f), 9200);
		scene.OnRuntimeStart();
		NavigationSystem* navigation = NavigationSystem::Get(scene);
		REQUIRE(navigation);
		REQUIRE(navigation->GetQuery());
		Step(scene, 1);
		CHECK(navigation->GetAgentCount() == 1);

		Result<bool> set = navigation->SetDestination(agent, glm::vec3(4.0f, 0.0f, 0.0f));
		REQUIRE(set.IsOk());
		CHECK(*set);
		const NavMeshAgentComponent& state = agent.GetComponent<NavMeshAgentComponent>();
		CHECK(state.HasPath);
		CHECK(state.Destination.x == doctest::Approx(4.0f).epsilon(0.05));
		float farthestZ = 0.0f;
		int frames = 0;
		for (; frames < 60 * 20 && state.HasPath; frames++)
		{
			Step(scene, 1);
			farthestZ = std::max(farthestZ, std::abs(Position(scene, agent).z));
			CHECK(glm::length(state.Velocity) <= state.Speed + 0.01f);
		}
		CHECK(frames < 60 * 20);
		CHECK_FALSE(state.HasPath);
		CHECK(glm::distance(Position(scene, agent), glm::vec3(4.0f, 0.0f, 0.0f)) < 0.2f);
		CHECK(state.RemainingDistance < 0.1f);
		// It went around the wall's end, not through it.
		CHECK(farthestZ > 5.0f);
		// At 3.5 m/s along a ~14 m path: about 4 s.
		CHECK(frames > 60 * 3);
		// It turned to face the way it walked (-Z forward) and stands still at the end.
		Step(scene, 30);
		CHECK(glm::length(state.Velocity) < 0.05f);
		scene.OnRuntimeStop();
		CHECK(GetNavigationAssertFailureCount() == 0);
	}

	TEST_CASE("Navigation: StoppingDistance, Stop, IsStopped, Warp and agents moved by scripts")
	{
		Scene scene("Controls");
		Entity surface = MakeLevel(scene);
		BakedSurface baked(surface);
		Entity agent = AddAgent(scene, "Agent", glm::vec3(-6.0f, 0.0f, 7.0f), 9300);
		NavMeshAgentComponent& state = agent.GetComponent<NavMeshAgentComponent>();
		state.StoppingDistance = 2.0f;
		scene.OnRuntimeStart();
		NavigationSystem& navigation = *NavigationSystem::Get(scene);
		Step(scene, 1);
		REQUIRE(*navigation.SetDestination(agent, glm::vec3(6.0f, 0.0f, 7.0f)));
		CHECK(WalkUntilArrived(scene, agent, 600) <= 600);
		Step(scene, 60);
		// It brakes once within StoppingDistance, so it rests a braking distance (v^2 / 2a = 0.77 m) closer.
		CHECK(Position(scene, agent).x > 4.0f);
		CHECK(Position(scene, agent).x < 5.0f);
		CHECK(state.RemainingDistance < 2.0f);

		// IsStopped pauses without losing the path; clearing it walks on.
		REQUIRE(*navigation.SetDestination(agent, glm::vec3(-6.0f, 0.0f, 7.0f)));
		state.StoppingDistance = 0.0f;
		Step(scene, 30);
		state.IsStopped = true;
		Step(scene, 60);
		const glm::vec3 paused = Position(scene, agent);
		Step(scene, 30);
		CHECK(glm::distance(Position(scene, agent), paused) < 0.01f);
		CHECK(state.HasPath);
		state.IsStopped = false;
		CHECK(WalkUntilArrived(scene, agent, 600) <= 600);
		CHECK(Position(scene, agent).x == doctest::Approx(-6.0f).epsilon(0.05));

		// Stop drops the path.
		REQUIRE(*navigation.SetDestination(agent, glm::vec3(6.0f, 0.0f, 7.0f)));
		Step(scene, 10);
		REQUIRE(navigation.Stop(agent).IsOk());
		CHECK_FALSE(state.HasPath);
		CHECK(std::isinf(state.RemainingDistance));
		Step(scene, 60);
		const glm::vec3 halted = Position(scene, agent);
		Step(scene, 30);
		CHECK(glm::distance(Position(scene, agent), halted) < 0.01f);

		// Warp jumps; off the navmesh it refuses.
		REQUIRE(*navigation.Warp(agent, glm::vec3(5.0f, 0.3f, -7.0f)));
		CHECK(glm::distance(Position(scene, agent), glm::vec3(5.0f, 0.0f, -7.0f)) < 0.2f);
		CHECK_FALSE(*navigation.Warp(agent, glm::vec3(100.0f, 0.0f, 0.0f)));
		CHECK_FALSE(*navigation.SetDestination(agent, glm::vec3(100.0f, 0.0f, 0.0f)));
		CHECK(navigation.SetDestination(agent, glm::vec3(std::nanf(""), 0.0f, 0.0f)).IsError());
		Entity other = scene.CreateEntity("Not an agent");
		CHECK(navigation.SetDestination(other, glm::vec3(0.0f)).IsError());

		// UpdatePosition false: the agent steers, the entity stays where scripts put it, and the agent follows it.
		state.UpdatePosition = false;
		REQUIRE(*navigation.SetDestination(agent, glm::vec3(5.0f, 0.0f, 7.0f)));
		Step(scene, 30);
		CHECK(glm::distance(Position(scene, agent), glm::vec3(5.0f, 0.0f, -7.0f)) < 0.2f);
		CHECK(glm::length(state.Velocity) > 1.0f);
		agent.GetTransform().Translation = glm::vec3(5.0f, 0.0f, 6.0f);
		Step(scene, 2);
		CHECK(state.RemainingDistance < 1.5f);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Navigation: agents walking at each other avoid each other")
	{
		Scene scene("Crowd");
		Entity surface = MakeLevel(scene);
		BakedSurface baked(surface);
		Entity left = AddAgent(scene, "Left", glm::vec3(-8.0f, 0.0f, 7.0f), 9400);
		Entity right = AddAgent(scene, "Right", glm::vec3(8.0f, 0.0f, 7.0f), 9401);
		scene.OnRuntimeStart();
		NavigationSystem& navigation = *NavigationSystem::Get(scene);
		Step(scene, 1);
		REQUIRE(*navigation.SetDestination(left, glm::vec3(8.0f, 0.0f, 7.0f)));
		REQUIRE(*navigation.SetDestination(right, glm::vec3(-8.0f, 0.0f, 7.0f)));
		float closest = 100.0f;
		for (int frame = 0; frame < 60 * 10; frame++)
		{
			Step(scene, 1);
			closest = std::min(closest, glm::distance(Position(scene, left), Position(scene, right)));
		}
		// Radii 0.5 each: they pass without overlapping much, and both arrive.
		CHECK(closest > 0.8f);
		CHECK(glm::distance(Position(scene, left), glm::vec3(8.0f, 0.0f, 7.0f)) < 0.5f);
		CHECK(glm::distance(Position(scene, right), glm::vec3(-8.0f, 0.0f, 7.0f)) < 0.5f);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Navigation: crowds simulate the same every run")
	{
		auto run = []() {
			Scene scene("Deterministic");
			Entity surface = MakeLevel(scene);
			BakedSurface baked(surface);
			std::vector<Entity> agents;
			for (int i = 0; i < 6; i++)
				agents.push_back(AddAgent(scene, "Agent", glm::vec3(-8.0f, 0.0f, -6.0f + 2.0f * static_cast<float>(i)), 9500 + static_cast<uint64_t>(i)));
			scene.OnRuntimeStart();
			Step(scene, 1);
			for (size_t i = 0; i < agents.size(); i++)
				CHECK(NavigationSystem::Get(scene)->SetDestination(agents[i], glm::vec3(8.0f, 0.0f, 6.0f - 2.0f * static_cast<float>(i))).IsOk());
			Step(scene, 240);
			std::vector<glm::vec3> positions;
			for (Entity agent : agents)
				positions.push_back(Position(scene, agent));
			scene.OnRuntimeStop();
			return positions;
		};
		const std::vector<glm::vec3> first = run();
		const std::vector<glm::vec3> second = run();
		REQUIRE(first.size() == second.size());
		for (size_t i = 0; i < first.size(); i++)
		{
			INFO("agent " << i);
			CHECK(first[i] == second[i]);
		}
	}

	TEST_CASE("Navigation: missing navmeshes and off-mesh agents are reported once, never simulated")
	{
		Scene scene("Missing");
		AddBox(scene, "Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f), 9601);
		Entity agent = AddAgent(scene, "Lost", glm::vec3(0.0f), 9600);
		scene.OnRuntimeStart();
		NavigationSystem& navigation = *NavigationSystem::Get(scene);
		Step(scene, 3);
		CHECK(navigation.GetQuery() == nullptr);
		CHECK(navigation.GetAgentCount() == 0);
		CHECK_FALSE(*navigation.SetDestination(agent, glm::vec3(1.0f, 0.0f, 0.0f)));

		// A bake at run time is picked up; an agent far off the navmesh waits until warped onto it.
		Entity surface = scene.CreateEntityWithUUID(UUID(9602), "Level");
		surface.AddComponent<NavMeshSurfaceComponent>();
		agent.GetTransform().Translation = glm::vec3(0.0f, 30.0f, 0.0f);
		BakedSurface baked(surface);
		Step(scene, 3);
		CHECK(navigation.GetQuery() != nullptr);
		CHECK(navigation.GetAgentCount() == 0);
		REQUIRE(*navigation.Warp(agent, glm::vec3(2.0f, 0.0f, 2.0f)));
		Step(scene, 1);
		CHECK(navigation.GetAgentCount() == 1);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Navigation: agents wider than the crowd allows are clamped with one warning (regression)")
	{
		// The crowd is made for agents up to 4 x the baked AgentRadius (2 m here); a 10 m agent used to scan
		// its grid with a 120 m query range every frame.
		Scene scene("Giant");
		Entity surface = MakeLevel(scene);
		BakedSurface baked(surface);
		Entity giant = AddAgent(scene, "Giant", glm::vec3(-4.0f, 0.0f, 3.0f), 9650);
		giant.GetComponent<NavMeshAgentComponent>().Radius = 10.0f;
		Tests::LogCapture log;
		scene.OnRuntimeStart();
		NavigationSystem& navigation = *NavigationSystem::Get(scene);
		Step(scene, 1);
		REQUIRE(navigation.GetAgentCount() == 1);
		REQUIRE(*navigation.SetDestination(giant, glm::vec3(-4.0f, 0.0f, -3.0f)));
		// Another parameter edit applies the parameters again: still one warning.
		giant.GetComponent<NavMeshAgentComponent>().Speed = 4.0f;
		Step(scene, 120);
		CHECK(Position(scene, giant).z < 0.0f);
		size_t warnings = 0;
		for (const LogEntry& entry : log.GetEntries())
			warnings += Contains(entry.Message, "'Giant' has Radius 10 but the navmesh's agents reach 2 at most") ? 1 : 0;
		INFO(log.Describe());
		CHECK(warnings == 1);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Navigation: an agent under a parent scaled to zero keeps its local position (regression)")
	{
		// The parent's world matrix has no inverse: writing the agent's position through it made it NaN.
		Scene scene("Flat");
		Entity surface = MakeLevel(scene);
		BakedSurface baked(surface);
		Entity holder = scene.CreateEntityWithUUID(UUID(9660), "Holder");
		holder.GetTransform().Translation = glm::vec3(-4.0f, 0.0f, 3.0f);
		holder.GetTransform().Scale = glm::vec3(0.0f);
		Entity agent = AddAgent(scene, "Flat", glm::vec3(0.0f), 9661);
		REQUIRE(scene.SetParent(agent, holder, false).IsOk());
		scene.OnRuntimeStart();
		NavigationSystem& navigation = *NavigationSystem::Get(scene);
		Step(scene, 1);
		REQUIRE(navigation.GetAgentCount() == 1);
		REQUIRE(*navigation.SetDestination(agent, glm::vec3(-4.0f, 0.0f, -3.0f)));
		Step(scene, 30);
		const glm::vec3 local = agent.GetTransform().Translation;
		CHECK(std::isfinite(local.x));
		CHECK(std::isfinite(local.y));
		CHECK(std::isfinite(local.z));
		CHECK(local == glm::vec3(0.0f));
		// The parent scaled back: the agent follows the crowd again.
		holder.GetTransform().Scale = glm::vec3(1.0f);
		Step(scene, 30);
		CHECK(agent.GetTransform().Translation != glm::vec3(0.0f));
		scene.OnRuntimeStop();
	}

	TEST_CASE("Navigation: NavMeshAgent methods and fields through reflection")
	{
		Scene scene("Reflection");
		Entity surface = MakeLevel(scene);
		BakedSurface baked(surface);
		Entity agent = AddAgent(scene, "Agent", glm::vec3(-4.0f, 0.0f, 7.0f), 9700);
		scene.OnRuntimeStart();
		Step(scene, 1);
		const ComponentInfo* info = ComponentRegistry::Find("NavMeshAgent");
		REQUIRE(info);
		const MethodInfo* setDestination = info->FindMethod("SetDestination");
		REQUIRE(setDestination);
		Result<Value> result = setDestination->Invoke(scene, agent.GetHandle(), std::vector<Value>{ Value::Vec3(glm::vec3(4.0f, 0.0f, 7.0f)) });
		REQUIRE(result.IsOk());
		CHECK(result->GetBool());
		CHECK(setDestination->Invoke(scene, agent.GetHandle(), std::vector<Value>{}).IsError());
		CHECK(setDestination->Invoke(scene, agent.GetHandle(), std::vector<Value>{ Value::String("east") }).IsError());
		Step(scene, 10);
		CHECK(info->FindMethod("Stop")->Invoke(scene, agent.GetHandle(), std::vector<Value>{}).IsOk());
		CHECK_FALSE(agent.GetComponent<NavMeshAgentComponent>().HasPath);
		Result<Value> warped = info->FindMethod("Warp")->Invoke(scene, agent.GetHandle(), std::vector<Value>{ Value::Vec3(glm::vec3(0.0f, 0.0f, -8.0f)) });
		REQUIRE(warped.IsOk());
		CHECK(warped->GetBool());
		// Runtime fields are never saved.
		const FieldInfo* remaining = info->FindField("RemainingDistance");
		REQUIRE(remaining);
		CHECK_FALSE(remaining->IsSerialized());
		CHECK(remaining->HasFlag(FieldFlags::ReadOnly));
		CHECK_FALSE(info->FindField("Speed")->HasFlag(FieldFlags::RuntimeOnly));
		scene.OnRuntimeStop();
		// Without a running scene the methods say so.
		CHECK(setDestination->Invoke(scene, agent.GetHandle(), std::vector<Value>{ Value::Vec3(glm::vec3(0.0f)) }).IsError());
	}
}
