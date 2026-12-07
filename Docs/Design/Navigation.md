# Navigation design

Design of Melaphyre's navigation: baking where agents can walk (Recast), the .navmesh asset and its
validation, queries and agents with steering and avoidance (Detour and DetourCrowd), the scripting, C#,
editor and command surfaces and the tests. Contract: Architecture §4.23.

Contents: 1 Scope · 2 Baking · 3 The NavMesh asset · 4 Runtime · 5 Scripting and C# · 6 Editor and commands ·
7 Agents and physics · 8 Errors and limits · 9 Test plan · 10 Rejected alternatives

---

## 1. Scope

Goals (an independent review: "no navigation: every game with enemies needs path finding"):

- A `NavMeshSurface` component bakes the walkable area of the scene's static geometry for an agent size
  (radius, height, max slope, step height) into a `.navmesh` asset next to the scene: editor command and an
  Inspector button. Exported games load it like every asset (from `Assets.mpak`).
- A `NavMeshAgent` component walks its entity along paths with Detour's crowd: speed, acceleration, angular
  speed, stopping distance, radius, height, obstacle avoidance; `SetDestination`, `Stop`, `Warp`, runtime
  state (`hasPath`, `remainingDistance`, `isStopped`, `velocity`, `destination`).
- Queries: `NavMesh.FindPath`, `NavMesh.Raycast`, `NavMesh.SamplePosition`.
- Lua, C#, editor commands, a debug overlay (navmesh outlines, agent paths).
- Untrusted files: a malformed or truncated `.navmesh` is refused with an error; Detour never sees unchecked
  data.

Non-goals for 1.0 (Roadmap "Known gaps"): tiled and streamed navmeshes (one tile per surface; very large
levels need a coarser voxel size), more than one navmesh per scene (agents use the first baked surface),
agent types (one baked agent size), area types and costs, off-mesh links (jumps, ladders), dynamic obstacles
and carving, run-time re-baking, NavMeshModifier/NavMeshLink components, and moving the agent with root
motion.

## 2. Baking

`Navigation/NavMeshBuilder` (main thread, deterministic):

1. **Collect** (`CollectNavMeshGeometry`): active entities on the surface's `IncludeLayers` (only its own
   subtree with `CollectChildrenOnly`), skipping anything with a `Rigidbody`, `CharacterController` or
   `NavMeshAgent` on it or above it (moving things never bake). `UseGeometry = PhysicsColliders` takes box,
   sphere and capsule colliders (Unity's scale rules from `ColliderGeometry`; spheres and capsules as 12 x 6
   segment meshes) and mesh colliders; `RenderMeshes` takes MeshRenderers. Triggers are skipped. Mesh
   triangles come from the same provider as mesh colliders (`LoadMeshColliderFromAssets`); mirrored
   transforms flip winding back to counter-clockwise. A source that cannot be read, or whose transform or
   size is not finite, is a warning in the result. At most 4 M triangles.
2. **Voxelize** (Recast, `rcConfig` from the surface): cell size `VoxelSize` (0 = AgentRadius / 3), cell
   height half of it, walkable height/climb/radius in voxels, max edge 12 m, simplification 1.3, regions
   smaller than `MinRegionArea` dropped, detail sampling 6 cells. Voxel counts are computed in float and
   checked before any conversion to int: grids above 2048 x 2048 voxels, levels more than 8191 voxels high
   (Recast keeps span heights in 13 bits and would flatten the rest; voxels are half `VoxelSize` high) and
   agents above 255 voxels are refused with the reason ("raise VoxelSize"); bounds that are not finite are
   refused too. Rasterize, filter (low obstacles, ledges, low headroom), compact, erode by the agent
   radius, regions (watershed), contours, polygons (6 vertices per polygon) and height detail.
3. **Detour tile** (`dtCreateNavMeshData`, one tile at (0, 0, 0), bounding-volume tree built): every polygon
   gets area 0 and flag 1 (walkable). Polygons above 32767 or vertices above 65534 are refused.

`navigation.bake` writes the result next to the scene (`Assets/Scenes/Level.navmesh`; with several surfaces
the entity's ID is appended; a surface keeps its file on re-bakes when the file is one of this scene's names,
so a scene saved under another name, or a surface copied from another scene, never overwrites the other
scene's navmesh), imports it at once also with import workers (a new or the same handle) and assigns
`NavMeshData` (undoable; the file write is undone too).

## 3. The NavMesh asset

`NavMeshData` (AssetType `NavMesh`, importer `NavMesh` for `.navmesh`, background-safe, reads through
`ImportContext::ReadFile` and so through the VirtualFileSystem):

```
"MPNAVMSH" | u32 file version (1) | 7 f32 bake settings | u32 tile size | Detour tile data
```

Little-endian (every supported platform). `NavMeshData::Deserialize` refuses: short files, other magic,
newer versions, settings that are not finite or outside the NavMeshSurface's ranges (the query and crowd boxes
come from them), a tile size that is not exactly the rest of the file.
`ValidateNavMeshTile` then reads the Detour header and arrays the way `dtNavMesh::addTile` and the queries do:

- header: Detour magic and version, tile (0, 0, 0), every count within limits (no size computation can
  overflow), at least one polygon and one link slot (addTile writes `links[maxLinkCount - 1]`), no off-mesh
  connections (bakes make none), one detail mesh per polygon, at most 2 bounding-volume nodes per polygon,
  finite agent sizes, bounds within 1e6 m of the origin and 0.5 m to 100 km across in x and z (Detour divides
  by the tile's size and loops over every tile cell a query box touches), a bounding-volume scale that fits
  16 bits over the tile;
- the exact byte size of the arrays (4-byte aligned, Detour's layout);
- vertices and detail vertices finite and within 1e6 m; ground polygons of 3 to 6 vertices, vertex indices in
  range, internal neighbours in range; detail meshes inside the detail arrays with at least one triangle, one
  of them on the polygon's boundary (Detour's nearest-point search dereferences a boundary edge), detail
  triangle indices in range; bounding-volume leaves in range and escape indices inside the tree.

Queries refuse points beyond 1e6 m and limit search boxes to 32 navmesh widths along x and z (and the crowd's
placement box to 8), so no input makes Detour's tile loop long.

`NavMeshQuery::Create` validates again (anything else could construct a `NavMeshData`), copies the tile into
Detour's allocator and lets Detour own it. Recast and Detour assertions go to the log and a counter that
tests check (`GetNavigationAssertFailureCount`).

## 4. Runtime

`NavigationSystem` (`ISceneSystem` "Navigation", order 100: after scripts and plugins, so a destination set
in `OnUpdate` moves the agent the same frame; not in Simulate mode):

- Loads the first active baked `NavMeshSurface` in hierarchy order (others are warned about). It looks again
  when the surfaces or their `NavMeshData` change (a hash over the surface components and their navmeshes'
  asset versions, so a re-import with the same handle counts): agents are then put on the new navmesh.
- `NavMeshQuery`: `dtNavMesh` + `dtNavMeshQuery` (4096 nodes) + a filter that includes every polygon. The
  search box for "points on the navmesh" is the baked agent's size (2·radius, height, 2·radius).
- `dtCrowd` (256 agents, four avoidance qualities, Recast's demo settings), made for agents up to 4 x the
  baked `AgentRadius` (at least 1 m, at most 8 navmesh widths): a larger `Radius` is clamped to that with
  one warning (the crowd's proximity grid is sized for it). Each frame: agents are synced in
  UUID order (added, removed, parameters, `IsStopped`), the crowd updates with the frame's delta, and each
  agent's position (plus `BaseOffset`), yaw (towards its horizontal velocity at `AngularSpeed`; forward is
  −Z) and runtime fields are written back (not through a parent scaled to zero: the agent keeps its local
  position until the parent can be inverted again). `remainingDistance` is the length through Detour's corner
  look-ahead plus the straight line from the last corner when the path continues beyond it.
- Arrival: within `max(StoppingDistance, 0.05)` the agent's path ends (`hasPath` false); with a stopping
  distance it brakes from there, so it rests a braking distance (v²/2a) closer. An unreachable destination
  makes the agent walk as close as it can and wait there (`hasPath` stays true).
- An agent placed off the navmesh warns once and waits until `Warp` puts it on.

## 5. Scripting and C#

Lua:

```lua
local agent = self.entity:GetComponent("NavMeshAgent")
agent:SetDestination(target.transform.position)    -- false: no navmesh point near it
if not agent.hasPath and agent.remainingDistance < 0.5 then ... end
agent.isStopped = true                              -- pause (keeps the path); agent:Stop() drops it
local path, complete = NavMesh.FindPath(a, b)       -- corners, or nil off the navmesh
local hit = NavMesh.Raycast(a, b)                   -- {hit, position, normal, distance}
local point = NavMesh.SamplePosition(p, 2)          -- nearest navmesh point within 2 m, or nil
```

The agent's settings are reflected fields; `HasPath`, `RemainingDistance`, `Velocity`, `Destination` are
runtime-only read-only fields and `IsStopped` a runtime-only writable one (never saved). C#:
`Melaphyre.NavMesh` (`HasNavMesh`, `FindPath`, `Raycast`, `SamplePosition`, `SetDestination`, `Stop`,
`SetStopped`, `Warp`, `GetAgent` → `NavMeshAgentState`) through `InvokeEngineJson("NavMesh.<Function>")`.

## 6. Editor and commands

- `navigation.bake {entity?}`: bakes (default: the scene's first surface), writes, imports, assigns; returns
  polygons, vertices, bounds, sources and warnings. Edit mode only.
- `navigation.info`: the surfaces with their navmeshes, and in play mode every agent's position, path state,
  destination, remaining distance and velocity.
- `navigation.findPath {from, to}`: play mode; a path's corners.
- The Inspector shows Bake and the baked size under a NavMeshSurface. The Scene view's navigation toggle
  (`view.setOptions {"navigation": true}`, on by default) draws baked navmeshes (cyan outlines just above the
  surface) and, in play mode, agents' paths ahead (yellow).

## 7. Agents and physics

The agent moves its entity's transform. With a kinematic `Rigidbody` physics follows (MoveKinematic); a
dynamic body would be teleported every frame (don't). For collisions against the world, use a
`CharacterController`: set `UpdatePosition` false, read the agent's `velocity` and call
`controller:Move(velocity * dt)`; the agent follows the entity along the navmesh (its corridor moves to the
entity's position each frame). `UpdateRotation` false leaves turning to scripts (or an Animator).

## 8. Errors and limits

Bakes: 4 M triangles, 2048 x 2048 voxels, 8191 voxels high, 255 voxels of agent size, 32767 polygons, 65534
vertices.
Runtime: 256 agents (the rest warn once), paths up to 512 polygons; points within 1e6 m of the origin;
`SamplePosition` searches at most 32 navmesh widths around the point. Errors name the entity and what to change.

## 9. Test plan

- `Melaphyre-Tests/src/Navigation/NavigationTests.cpp`: collection (triggers, bodies, slopes, empty scenes,
  colliders that are not finite), bakes too wide, too tall or with too large an agent at legal voxel sizes,
  raw geometry with points past the float range, NaN or bad indices, the outline drawn once per edge, paths
  around a wall, raycasts, sample positions; file round trip, every truncation,
  corrupted header fields and array entries one by one, 300 rounds of deterministic bit flips that must be
  refused or stay safe to query; agents walking around a wall, stopping distance, `IsStopped`, `Stop`, `Warp`,
  scripts moving the entity; two agents avoiding each other; determinism (two runs identical); missing
  navmeshes and off-mesh agents; agents wider than the crowd (clamped, one warning); agents under a parent
  scaled to zero; reflection methods and runtime fields.
- `Editor/NavigationCommandTests.cpp`: bakes, re-bakes and undo; with import workers the new navmesh is loaded
  when the command returns and a play scene follows a re-import; a scene saved under another name writes its
  own file.
- Lua `Navigation/NavMesh.test.lua` (with `Test.BakeNavMesh`), editor `navigation.*` command tests, a C#
  plugin test, and the FeatureTest `Navigation` suite on a baked `.navmesh` asset (also inside the export's
  archive).

## 10. Rejected alternatives

- **Tiled navmeshes from the start.** Tiles add streaming, tile caches and cross-tile links; one tile covers
  the small and medium levels games made with Melaphyre have. Tiles are the path to large worlds later.
- **Saving Recast's intermediate data.** Only Detour's tile is needed at run time; Recast runs in the editor.
- **Trusting Detour's own checks.** Detour checks only magic and version, then indexes with every count in
  the file; a crafted file would read and write out of bounds.
- **Moving agents with physics forces.** Steering through forces fights Detour's crowd integration; the
  `UpdatePosition` switch hands movement to scripts and controllers instead.
