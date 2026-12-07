#include "mppch.h"
#include "NavMeshBuilder.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Physics/ColliderGeometry.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <Recast.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace Melaphyre {

	static_assert(MaxNavMeshGridHeight == RC_SPAN_MAX_HEIGHT);

	namespace {

		constexpr uint32_t SphereSegments = 12;
		constexpr uint32_t SphereRings = 6;

		// Appends a convex shape's triangles, turning each one to face away from `center`.
		struct GeometryWriter
		{
			NavMeshInputGeometry& Out;

			bool Full() const { return Out.Indices.size() / 3 >= MaxNavMeshTriangles; }

			void Triangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& center)
			{
				if (Full() || !Math::IsFinite(a) || !Math::IsFinite(b) || !Math::IsFinite(c))
					return;
				const glm::vec3 normal = glm::cross(b - a, c - a);
				const bool outward = glm::dot(normal, (a + b + c) / 3.0f - center) >= 0.0f;
				const auto base = static_cast<uint32_t>(Out.Vertices.size());
				Out.Vertices.push_back(a);
				Out.Vertices.push_back(outward ? b : c);
				Out.Vertices.push_back(outward ? c : b);
				Out.Indices.insert(Out.Indices.end(), { base, base + 1, base + 2 });
			}
		};

		void AppendBox(GeometryWriter& writer, const glm::vec3& position, const glm::quat& rotation, const glm::vec3& half)
		{
			glm::vec3 corners[8];
			for (int i = 0; i < 8; i++)
			{
				const glm::vec3 local((i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z);
				corners[i] = position + rotation * local;
			}
			// Each face as two triangles (corner indices by axis bits).
			constexpr int Faces[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 3, 7, 5 } };
			for (const auto& face : Faces)
			{
				writer.Triangle(corners[face[0]], corners[face[1]], corners[face[2]], position);
				writer.Triangle(corners[face[0]], corners[face[2]], corners[face[3]], position);
			}
		}

		// A sphere (halfHeight 0) or capsule along local Y: rings of a UV sphere split at the equator.
		void AppendCapsule(GeometryWriter& writer, const glm::vec3& position, const glm::quat& rotation, float radius, float halfHeight)
		{
			std::vector<glm::vec3> rows; // (SphereRings + 2) rows of SphereSegments points
			const uint32_t rowCount = SphereRings + 2;
			for (uint32_t ring = 0; ring < rowCount; ring++)
			{
				// Rings 0..SphereRings/2 on the top half, the rest on the bottom half (the equator twice).
				const bool top = ring <= SphereRings / 2;
				const uint32_t index = top ? ring : ring - 1;
				const float polar = glm::pi<float>() * static_cast<float>(index) / static_cast<float>(SphereRings);
				const float y = std::cos(polar) * radius + (top ? halfHeight : -halfHeight);
				const float r = std::sin(polar) * radius;
				for (uint32_t segment = 0; segment < SphereSegments; segment++)
				{
					const float azimuth = glm::two_pi<float>() * static_cast<float>(segment) / static_cast<float>(SphereSegments);
					rows.push_back(position + rotation * glm::vec3(std::cos(azimuth) * r, y, std::sin(azimuth) * r));
				}
			}
			for (uint32_t ring = 0; ring + 1 < rowCount; ring++)
			{
				for (uint32_t segment = 0; segment < SphereSegments; segment++)
				{
					const uint32_t next = (segment + 1) % SphereSegments;
					const glm::vec3& a = rows[ring * SphereSegments + segment];
					const glm::vec3& b = rows[ring * SphereSegments + next];
					const glm::vec3& c = rows[(ring + 1) * SphereSegments + next];
					const glm::vec3& d = rows[(ring + 1) * SphereSegments + segment];
					if (glm::distance(a, b) > 1.0e-6f)
						writer.Triangle(a, b, c, position);
					if (glm::distance(c, d) > 1.0e-6f)
						writer.Triangle(a, c, d, position);
				}
			}
		}

		void AppendMesh(GeometryWriter& writer, const MeshColliderData& mesh, const glm::mat4& world)
		{
			// A mirroring transform turns the mesh's counter-clockwise triangles clockwise.
			const bool mirrored = glm::determinant(glm::mat3(world)) < 0.0f;
			for (size_t i = 0; i + 2 < mesh.Indices.size() && !writer.Full(); i += 3)
			{
				const uint32_t ia = mesh.Indices[i];
				const uint32_t ib = mesh.Indices[i + 1];
				const uint32_t ic = mesh.Indices[i + 2];
				if (ia >= mesh.Positions.size() || ib >= mesh.Positions.size() || ic >= mesh.Positions.size())
					continue;
				const glm::vec3 a = glm::vec3(world * glm::vec4(mesh.Positions[ia], 1.0f));
				const glm::vec3 b = glm::vec3(world * glm::vec4(mesh.Positions[ib], 1.0f));
				const glm::vec3 c = glm::vec3(world * glm::vec4(mesh.Positions[ic], 1.0f));
				if (!Math::IsFinite(a) || !Math::IsFinite(b) || !Math::IsFinite(c))
					continue;
				const auto base = static_cast<uint32_t>(writer.Out.Vertices.size());
				writer.Out.Vertices.insert(writer.Out.Vertices.end(), { a, mirrored ? c : b, mirrored ? b : c });
				writer.Out.Indices.insert(writer.Out.Indices.end(), { base, base + 1, base + 2 });
			}
		}

		// Whether a Rigidbody (or a moving controller) owns the entity: such geometry moves and is not baked.
		bool IsDynamic(Entity entity)
		{
			for (Entity current = entity; current; current = current.GetParent())
			{
				if (current.HasComponent<RigidbodyComponent>() || current.HasComponent<CharacterControllerComponent>() || current.HasComponent<NavMeshAgentComponent>())
					return true;
			}
			return false;
		}

		bool IsUnder(Entity entity, Entity root)
		{
			for (Entity current = entity; current; current = current.GetParent())
			{
				if (current == root)
					return true;
			}
			return false;
		}

		// False when the collider is left out: no size, or a transform or size that is not finite.
		template<typename T>
		bool AppendCollider(GeometryWriter& writer, const T& collider, const glm::mat4& world)
		{
			if (!Math::IsFinite(world))
				return false;
			glm::vec3 position;
			glm::quat rotation;
			glm::vec3 scale;
			DecomposeColliderTransform(world, position, rotation, scale);
			const EffectiveCollider effective = ComputeEffectiveCollider(collider, scale);
			if (!effective.Valid)
				return true; // nothing to bake, as in physics (no warning)
			const glm::vec3 center = position + rotation * effective.Center;
			if (!Math::IsFinite(center) || !Math::IsFinite(rotation) || !Math::IsFinite(effective.HalfExtents) || !std::isfinite(effective.Radius) || !std::isfinite(effective.HalfCylinderHeight))
				return false;
			if (effective.Type == ColliderType::Box)
				AppendBox(writer, center, rotation, effective.HalfExtents);
			else
				AppendCapsule(writer, center, rotation, effective.Radius, effective.Type == ColliderType::Capsule ? effective.HalfCylinderHeight : 0.0f);
			return true;
		}

		// Recast objects freed on every path.
		struct RecastDeleter
		{
			void operator()(rcHeightfield* value) const { rcFreeHeightField(value); }
			void operator()(rcCompactHeightfield* value) const { rcFreeCompactHeightfield(value); }
			void operator()(rcContourSet* value) const { rcFreeContourSet(value); }
			void operator()(rcPolyMesh* value) const { rcFreePolyMesh(value); }
			void operator()(rcPolyMeshDetail* value) const { rcFreePolyMeshDetail(value); }
		};
		template<typename T>
		using RecastPointer = std::unique_ptr<T, RecastDeleter>;

	}

	NavMeshBakeSettings MakeNavMeshBakeSettings(const NavMeshSurfaceComponent& surface)
	{
		NavMeshBakeSettings settings;
		settings.AgentRadius = std::max(0.0f, surface.AgentRadius);
		settings.AgentHeight = std::max(0.01f, surface.AgentHeight);
		settings.MaxSlope = std::clamp(surface.MaxSlope, 0.0f, 89.0f);
		settings.StepHeight = std::max(0.0f, surface.StepHeight);
		settings.CellSize = surface.VoxelSize > 0.0f ? surface.VoxelSize : std::max(0.01f, settings.AgentRadius / 3.0f);
		settings.CellHeight = settings.CellSize * 0.5f;
		settings.MinRegionArea = std::max(0.0f, surface.MinRegionArea);
		return settings;
	}

	NavMeshInputGeometry CollectNavMeshGeometry(Entity surface, const MeshColliderProvider& meshes)
	{
		NavMeshInputGeometry geometry;
		if (!surface || !surface.HasComponent<NavMeshSurfaceComponent>())
			return geometry;
		Scene& scene = *surface.GetScene();
		const NavMeshSurfaceComponent& settings = surface.GetComponent<NavMeshSurfaceComponent>();
		GeometryWriter writer{ geometry };
		for (Entity entity : scene.GetEntitiesInHierarchyOrder())
		{
			if (!entity.IsActiveInHierarchy() || (settings.CollectChildrenOnly && !IsUnder(entity, surface)))
				continue;
			const uint32_t layer = entity.GetComponent<EntityInfoComponent>().Layer;
			if (layer >= 32 || (static_cast<uint32_t>(settings.IncludeLayers) & (1u << layer)) == 0 || IsDynamic(entity))
				continue;
			const glm::mat4 world = scene.GetWorldTransform(entity);
			const std::string& name = entity.GetName();
			auto addMesh = [&](AssetHandle handle) {
				if (static_cast<uint64_t>(handle) == 0 || !meshes)
					return;
				Result<MeshColliderData> mesh = meshes(handle);
				if (mesh.IsError())
				{
					geometry.Warnings.push_back(fmt::format("'{}': {}", name, mesh.GetError()));
					return;
				}
				AppendMesh(writer, *mesh, world);
				geometry.SourceCount++;
			};
			if (settings.UseGeometry == NavMeshGeometry::RenderMeshes)
			{
				if (const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>())
					addMesh(renderer->Mesh);
				continue;
			}
			auto addCollider = [&](const auto& collider) {
				if (AppendCollider(writer, collider, world))
					geometry.SourceCount++;
				else
					geometry.Warnings.push_back(fmt::format("'{}': its collider's position, rotation or size is not finite; it was left out", name));
			};
			if (const BoxColliderComponent* box = entity.TryGetComponent<BoxColliderComponent>(); box && !box->IsTrigger)
				addCollider(*box);
			if (const SphereColliderComponent* sphere = entity.TryGetComponent<SphereColliderComponent>(); sphere && !sphere->IsTrigger)
				addCollider(*sphere);
			if (const CapsuleColliderComponent* capsule = entity.TryGetComponent<CapsuleColliderComponent>(); capsule && !capsule->IsTrigger)
				addCollider(*capsule);
			if (const MeshColliderComponent* mesh = entity.TryGetComponent<MeshColliderComponent>(); mesh && !mesh->IsTrigger)
			{
				const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>();
				addMesh(static_cast<uint64_t>(mesh->Mesh) != 0 ? mesh->Mesh : (renderer ? renderer->Mesh : AssetHandle(0)));
			}
		}
		if (writer.Full())
			geometry.Warnings.push_back(fmt::format("the scene has more than {} triangles; the rest were left out", MaxNavMeshTriangles));
		return geometry;
	}

	Result<Ref<NavMeshData>> BakeNavMesh(const NavMeshInputGeometry& geometry, const NavMeshBakeSettings& settings)
	{
		MP_PROFILE_FUNCTION();

		if (geometry.Indices.empty())
			return Error("there is no geometry to bake (no static colliders or meshes on the surface's layers)");
		// CollectNavMeshGeometry leaves out what is not finite; other callers are checked here.
		if (geometry.Indices.size() % 3 != 0 || geometry.Vertices.size() > static_cast<size_t>(std::numeric_limits<int>::max()) || geometry.Indices.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
			return Error("the geometry is not a list of triangles");
		for (const glm::vec3& vertex : geometry.Vertices)
		{
			if (!Math::IsFinite(vertex))
				return Error("the geometry has points that are not finite");
		}
		for (uint32_t index : geometry.Indices)
		{
			if (index >= geometry.Vertices.size())
				return Error("the geometry has a triangle index past its {} points", geometry.Vertices.size());
		}
		const float values[] = { settings.AgentRadius, settings.AgentHeight, settings.MaxSlope, settings.StepHeight, settings.CellSize, settings.CellHeight, settings.MinRegionArea };
		for (float value : values)
		{
			if (!std::isfinite(value) || value < 0.0f)
				return Error("the bake settings must be finite and not negative");
		}
		if (settings.CellSize < 0.01f || settings.CellHeight < 0.005f)
			return Error("the voxel size ({}) must be at least 0.01", settings.CellSize);

		const auto vertexCount = static_cast<int>(geometry.Vertices.size());
		const auto triangleCount = static_cast<int>(geometry.Indices.size() / 3);
		const float* vertices = &geometry.Vertices[0].x;
		std::vector<int> triangles(geometry.Indices.begin(), geometry.Indices.end());

		// Voxel counts are worked out in float and checked before any cast to int (a cast of a count past
		// the int range is undefined).
		const float walkableHeight = std::ceil(settings.AgentHeight / settings.CellHeight);
		const float walkableClimb = std::floor(settings.StepHeight / settings.CellHeight);
		const float walkableRadius = std::ceil(settings.AgentRadius / settings.CellSize);
		if (!(walkableHeight <= 255.0f && walkableClimb <= 255.0f && walkableRadius <= 255.0f))
			return Error("the agent is too large for the voxel size (more than 255 voxels): raise VoxelSize");

		rcConfig config{};
		config.cs = settings.CellSize;
		config.ch = settings.CellHeight;
		config.walkableSlopeAngle = settings.MaxSlope;
		config.walkableHeight = static_cast<int>(walkableHeight);
		config.walkableClimb = static_cast<int>(walkableClimb);
		config.walkableRadius = static_cast<int>(walkableRadius);
		config.maxEdgeLen = static_cast<int>(12.0f / config.cs);
		config.maxSimplificationError = 1.3f;
		config.minRegionArea = static_cast<int>(std::min(settings.MinRegionArea / (config.cs * config.cs), 1.0e9f));
		config.mergeRegionArea = 400;
		config.maxVertsPerPoly = DT_VERTS_PER_POLYGON;
		config.detailSampleDist = config.cs * 6.0f;
		config.detailSampleMaxError = config.ch;
		rcCalcBounds(vertices, vertexCount, config.bmin, config.bmax);
		// A little room above the highest point, so agents fit on top of it.
		config.bmax[1] += settings.AgentHeight;
		const float spanX = (config.bmax[0] - config.bmin[0]) / config.cs;
		const float spanY = (config.bmax[1] - config.bmin[1]) / config.ch;
		const float spanZ = (config.bmax[2] - config.bmin[2]) / config.cs;
		if (!std::isfinite(spanX) || !std::isfinite(spanY) || !std::isfinite(spanZ))
			return Error("the geometry's bounds are not finite");
		// rcCalcGridSize rounds to the nearest voxel.
		const float width = std::floor(spanX + 0.5f);
		const float depth = std::floor(spanZ + 0.5f);
		if (width > static_cast<float>(MaxNavMeshGridSize) || depth > static_cast<float>(MaxNavMeshGridSize))
			return Error("the geometry spans {:.0f} x {:.0f} voxels (at most {} per side): raise VoxelSize or bake a smaller area (CollectChildrenOnly, IncludeLayers)", width, depth, MaxNavMeshGridSize);
		// Recast stores span heights in 13 bits: a taller level would be flattened at the top.
		if (std::ceil(spanY) > static_cast<float>(MaxNavMeshGridHeight))
			return Error("the geometry is {:.0f} voxels high (at most {}; voxels are half VoxelSize high): raise VoxelSize or bake a smaller area (CollectChildrenOnly, IncludeLayers)", std::ceil(spanY), MaxNavMeshGridHeight);
		rcCalcGridSize(config.bmin, config.bmax, config.cs, &config.width, &config.height);

		rcContext context(false);
		RecastPointer<rcHeightfield> solid(rcAllocHeightfield());
		if (!solid || !rcCreateHeightfield(&context, *solid, config.width, config.height, config.bmin, config.bmax, config.cs, config.ch))
			return Error("out of memory for the voxel grid");
		std::vector<unsigned char> areas(static_cast<size_t>(triangleCount), 0);
		rcMarkWalkableTriangles(&context, config.walkableSlopeAngle, vertices, vertexCount, triangles.data(), triangleCount, areas.data());
		if (!rcRasterizeTriangles(&context, vertices, vertexCount, triangles.data(), areas.data(), triangleCount, *solid, config.walkableClimb))
			return Error("the geometry could not be voxelized");
		rcFilterLowHangingWalkableObstacles(&context, config.walkableClimb, *solid);
		rcFilterLedgeSpans(&context, config.walkableHeight, config.walkableClimb, *solid);
		rcFilterWalkableLowHeightSpans(&context, config.walkableHeight, *solid);

		RecastPointer<rcCompactHeightfield> compact(rcAllocCompactHeightfield());
		if (!compact || !rcBuildCompactHeightfield(&context, config.walkableHeight, config.walkableClimb, *solid, *compact))
			return Error("out of memory for the walkable voxels");
		solid.reset();
		if (!rcErodeWalkableArea(&context, config.walkableRadius, *compact) || !rcBuildDistanceField(&context, *compact) ||
			!rcBuildRegions(&context, *compact, 0, config.minRegionArea, config.mergeRegionArea))
			return Error("the walkable area could not be split into regions");

		RecastPointer<rcContourSet> contours(rcAllocContourSet());
		if (!contours || !rcBuildContours(&context, *compact, config.maxSimplificationError, config.maxEdgeLen, *contours))
			return Error("the walkable area's outlines could not be traced");
		RecastPointer<rcPolyMesh> polygons(rcAllocPolyMesh());
		if (!polygons || !rcBuildPolyMesh(&context, *contours, config.maxVertsPerPoly, *polygons))
			return Error("the walkable area could not be turned into polygons");
		RecastPointer<rcPolyMeshDetail> detail(rcAllocPolyMeshDetail());
		if (!detail || !rcBuildPolyMeshDetail(&context, *polygons, *compact, config.detailSampleDist, config.detailSampleMaxError, *detail))
			return Error("the navmesh's height detail could not be built");
		if (polygons->npolys == 0)
			return Error("nothing is walkable for the agent (check MaxSlope, AgentHeight and AgentRadius against the geometry)");
		if (polygons->nverts >= 0xFFFF || polygons->npolys > 0x7FFF)
			return Error("the navmesh has {} polygons and {} vertices (at most 32767 and 65534): raise VoxelSize", polygons->npolys, polygons->nverts);

		// One area (0) and one flag (walkable) for now.
		for (int i = 0; i < polygons->npolys; i++)
		{
			polygons->areas[i] = 0;
			polygons->flags[i] = 1;
		}
		dtNavMeshCreateParams parameters{};
		parameters.verts = polygons->verts;
		parameters.vertCount = polygons->nverts;
		parameters.polys = polygons->polys;
		parameters.polyAreas = polygons->areas;
		parameters.polyFlags = polygons->flags;
		parameters.polyCount = polygons->npolys;
		parameters.nvp = polygons->nvp;
		parameters.detailMeshes = detail->meshes;
		parameters.detailVerts = detail->verts;
		parameters.detailVertsCount = detail->nverts;
		parameters.detailTris = detail->tris;
		parameters.detailTriCount = detail->ntris;
		parameters.walkableHeight = settings.AgentHeight;
		parameters.walkableRadius = settings.AgentRadius;
		parameters.walkableClimb = settings.StepHeight;
		rcVcopy(parameters.bmin, polygons->bmin);
		rcVcopy(parameters.bmax, polygons->bmax);
		parameters.cs = config.cs;
		parameters.ch = config.ch;
		parameters.buildBvTree = true;
		unsigned char* data = nullptr;
		int size = 0;
		if (!dtCreateNavMeshData(&parameters, &data, &size) || data == nullptr || size <= 0)
			return Error("Detour could not build the navmesh tile");
		std::vector<uint8_t> bytes(data, data + size);
		dtFree(data);
		return NavMeshData::Create(std::move(bytes), settings);
	}

}
