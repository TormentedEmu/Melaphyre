# Instanced drawing and level of detail

Status: implemented on `feature/instancing`. Extends [SceneRenderer.md](SceneRenderer.md) (passes,
bindings) and [Materials.md](Materials.md) (surface shaders); contract in
[Architecture §4.8](../Architecture.md#48-renderer-melaphyrerenderer-platformvulkan).

The review's item 7: "Batch repeated meshes. Instanced drawing for entities that share a mesh and a
material should raise the measured ceiling several times over in scenes that repeat objects. Add LOD
after that." Before this work every mesh was its own draw call in every pass and only frustum culling
reduced the work: 10,000 static cubes ran at 90 frames per second and 50,000 at 17 (§7).

| Stage | What | Where |
|-------|------|-------|
| 1 | Instanced drawing in every pass, render statistics, the scene-side costs of many objects | `Renderer/InstanceBatching.*`, `Renderer/SceneRenderer*.cpp`, `shaders/Include/MeshInstances.hlsli`, `Scene/Scene.cpp` |
| 2 | `LODGroup`: levels by size on screen, quality settings, `_LOD<n>` model nodes, editor and scripting | `Renderer/LODSelection.*`, `Renderer/LODGroupRegistration.cpp`, `Renderer/RenderScene.cpp`, `Asset/LODGroupSetup.*` |
| 3 | Sample: thousands of trees and rocks with LODs, statistics on screen, a self-test and a benchmark | `Projects/InstancingDemo` |

Contents: 1 Principles · 2 Where the time went · 3 Instance data and shaders · 4 Batching ·
5 Level of detail · 6 Settings, statistics and tools · 7 Measurements · 8 Tests · 9 Limits and rejected
alternatives

---

## 1. Principles

1. **One shader path.** Every mesh draw of every pass reads its object from an instance buffer; a
   draw without instancing is an instanced draw of one. There is no second set of shaders to keep in
   step, and turning instancing off (`RenderSettings::Instancing`, Lua `Graphics.instancing`) draws
   the same pixels with one draw per object, which is what the comparisons and the image tests use.
2. **The same image.** Batching never changes what is drawn: opaque draws are order-independent after
   the depth prepass (the forward pass tests `GreaterEqual` without writing depth), blended draws keep
   their back-to-front order exactly (§4.4), and the prepass, forward and overlay passes compute
   positions with the same `precise` code.
3. **Deterministic.** Batches are sorted by keys built from build generations (never addresses), with a
   stable radix sort: the same scene loaded the same way batches the same way.
4. **No per-frame heap churn.** Every container keeps its capacity; the instance buffers grow by
   doubling and are rebuilt only then.

---

## 2. Where the time went

Profiling the 50,000-cube benchmark (§7) with the engine's Chrome-trace instrumentation
(`MP_ENABLE_PROFILING`) after instancing showed that draw submission had been only part of the cost:

| Per frame, 50,000 static cubes | With instancing only | After stage 1 |
|---|---|---|
| `Scene::UpdateWorldTransforms` (three times a frame) | 26 ms | 5.6 ms |
| `RenderScene::Extract` | 13 ms | 7.0 ms |
| Batching (`SceneRenderer::PrepareInstances`) | 4 ms | 3.0 ms |
| Recording the draws | — | a dozen draws per pass |

(The first column is a profile of the runtime once draws were instanced; the second the opt-in CPU benchmark
`Instancing benchmark: world transforms, extraction and batching of 50,000 cubes`, one transform update
measured and multiplied by three.)

So stage 1 also removes the per-object overheads of the scene walks (§5):

- **World transforms** keep an entity's matrix when its local transform, its parent and its parent's
  matrix are exactly what they were at the last update (`WorldTransformComponent` remembers the inputs it
  was composed from). Static entities cost no matrix work; anything that moves, re-parents or is
  invalidated is recomputed, and its children with it. The one piece of code that writes world
  matrices itself, the edit-mode animation preview, calls `WorldTransformComponent::Invalidate()`.
  `Math::ComposeTransform` builds `translate · rotate · scale` directly instead of with two matrix
  products (the same values).
- **The hierarchy order** (`Scene::GetHierarchyOrder`) is kept between walks: entity handles in
  hierarchy order with the position of each parent, compared on every call with the live hierarchy
  (the roots, and each node's handle, ID and child list: one linear pass without hash lookups) and
  rebuilt when anything moved. Children written directly (the serializer, reflection) are noticed like
  `SetParent`; a build that met a cycle or a dangling child reference is never reused, so those keep the
  old behaviour (an error per walk, the dangling child skipped). The world transforms and the render
  extraction walk it instead of looking every child up by its ID.
- **Component lookups** in those walks go through storages fetched once per walk: EnTT's
  `registry.get`/`try_get` find the storage in a hash map on every call. The entity map is EnTT's flat
  `dense_map`. Extraction remembers the last mesh and material it resolved (repeated objects use the
  same ones; each lookup was two hash-map searches).

---

## 3. Instance data and shaders

### 3.1 Data

`ShaderInterop/DrawConstants.h`:

```cpp
struct InstanceData          // 64 bytes, one per draw item (submesh of a renderer) and frame
{
	float4 WorldRow0;        // the rows of the affine world matrix, translation in w
	float4 WorldRow1;
	float4 WorldRow2;
	uint PickID;             // 0 = not pickable
	uint Flags;              // InstanceFlagMirrored, InstanceFlagReceiveShadows; bits 8-15 LOD level + 1
	uint Padding0, Padding1;
};
struct DrawConstants { uint FirstInstance; uint Padding0, Padding1, Padding2; };      // push, 16 B
struct ShadowDrawConstants { float4x4 ShadowViewProjection; uint FirstInstance; ... }; // push, 80 B
```

Two structured buffers per SceneRenderer, in space 1 of every layout that draws meshes (view,
view-lite, shadow, overlay mesh) at `t9` and `t10`:

- `g_Instances` (`StructuredBuffer<InstanceData>`): one record per draw item, written once per frame.
- `g_InstanceIndices` (`StructuredBuffer<uint>`): the instance index list. A batch's instances are
  `g_InstanceIndices[FirstInstance + SV_InstanceID]`; every pass appends its own lists (depth, forward,
  transparent, each shadow view, the outline), so a shadow view or the outline does not copy 64-byte
  records but 4-byte indices. With 50,000 objects and four cascades that is 3.2 MB of instance data and
  about 1.2 MB of indices per frame.

On Vulkan `SV_InstanceID` is the `InstanceIndex` built-in, which includes the draw's `firstInstance` (dxc
without `-fvk-support-nonzero-base-instance`; SceneRenderer.md §6.3), while D3D's starts at 0 in every draw.
The draws keep `startInstanceLocation` at 0 and pass the first instance in the push constants, so the
shaders mean the same on either convention.

### 3.2 Shaders

`Include/MeshInstances.hlsli` declares the buffers and the helpers (`LoadInstanceIndex`, `LoadInstance`,
`InstanceWorldPosition`, `InstanceWorldLinear`, `InstanceOrigin`, `InstanceMirror`, `InstanceLODLevel`).
`SceneBindings.hlsli` includes it under `MP_BIND_VIEW`; `ShadowDepth.hlsl` and `OverlayMesh.hlsl`
include it directly.

- Vertex stages read the instance and transform with it. `InstanceWorldPosition` is `precise` and is the
  only position transform of the prepass, the forward pass and the mesh overlays, so their depths stay
  bit-identical (the forward pass and the selection mask test against the prepass depth).
- `MeshVaryings` (forward, masked prepass, masked shadows) gains `nointerpolation uint InstanceIndex`
  at location 6. Pixel stages read the instance there: the object origin for `SurfaceInput.ObjectOrigin`,
  the receive-shadows flag, the pick ID, the LOD level of the debug view. The opaque prepass passes the
  pick ID itself.
- **The surface shader contract is unchanged**: user code sees the same `SurfaceInput` (including
  `ObjectOrigin`, now per instance) and `SurfaceOutput`. Surface programs are compiled from the
  engine's embedded sources, whose hash keys the shader cache, so existing projects recompile once.

### 3.3 Upload and synchronization

`SceneRenderer::UploadFrameData` writes both buffers with `writeBuffer` before the first pass. NVRHI
copies the data into upload memory at recording time and recycles that memory only after the GPU
finished the command list, and the copy into the device-local buffer is ordered after the previous
frame's draws by the barrier NVRHI's state tracking inserts. So the CPU never writes memory the GPU
reads, and several `Render()` calls of one renderer in a frame (captures, picks) are safe. The buffers
start at 1,024 entries and double when a frame needs more, up to the storage buffer range every Vulkan
device supports (2^27 bytes: 2,097,152 instance records, 33,554,432 indices; a frame that needs more is not
rendered and logs one error until it fits again); the binding sets that reference them are recreated when
a buffer is replaced (`m_InstanceBuffersGeneration`).

---

## 4. Batching (`Renderer/InstanceBatching.h`)

`InstanceBatcher` turns the extracted draw items into the batches of each pass; `SceneRenderer`
owns one and fills it in `PrepareInstances`, after extraction, the shadow cascades and the particle
batches are known and before the uploads.

### 4.1 What shares a draw

| Pass | Shares a draw when |
|------|--------------------|
| Depth prepass | same mesh and submesh, winding (mirrored or not), cull mode; masked items: the same material; under a material override (the editor's drag preview) the own material's sidedness too |
| Forward (opaque, transparent) | same mesh, submesh, material and winding |
| Shadows | same mesh, submesh, winding, cull mode; masked and blended items (alpha-tested shadows): the same material; as the prepass, the own material's sidedness under a material override |
| Selection outline | same mesh and submesh (no culling, no material), and the same mask value (selected or child) |
| Override pick (editor) | as the depth prepass, own sidedness included (each instance writes its own pick ID; a face is culled only where neither the override nor the own material is two-sided) |

"Same material" means the same `GpuMaterial`: two renderers with one `.mat` share it; a renderer's
material instance (a script changed a parameter) or a material with a surface shader is its own
material, so they batch with renderers of that same material only. The pipeline (shaders, surface
program, shading model, alpha mode, cull mode, winding) follows from the key. Skinned renderers draw
their own skinned vertex buffers (`SkinnedMeshCache`), so they are never batched with others; nothing
in the code treats them specially. `ReceiveShadows` and mirroring for the normals are per instance and
do not split batches.

The sort key (`MakeBatchKey`): state bits (masked, double-sided, mirrored winding) in the top three bits,
then 25 bits of the material's build generation, 24 of the mesh's and 12 of the submesh index. Keys only
group; `CanShareBatch` compares the real objects, so a generation sharing key bits with another can only
split a batch, never merge two.

### 4.2 Order

- **Depth**: the items front to back (RenderScene), sorted stably by key, so each batch's instances stay
  front to back; the batches then go front to back by their nearest instance. Without instancing this is
  exactly the old front-to-back order.
- **Forward**: by key: pipeline state, then material, then mesh (the old order).
- **Shadows**: the casters are sorted once per frame; each view (four cascades, a spot tile, six faces per
  point light) walks that order, culls each caster against the view (and the light's sphere) and appends
  runs of survivors.
- **Selection outline**: the selected entities' items, then their descendants' items, each sorted by key.
- **Override pick** (editor): the visible items drawn with a material override, sorted by the depth key.
- **Wireframe** (editor): the forward and transparent batches.

### 4.3 Sorting

`RadixSortByKey` (`Renderer/RadixSort.h`) is a stable least-significant-digit radix sort over 64-bit keys
that skips byte passes in which every key has the same digit; `RenderScene` sorts depths with it too
(`SortableFloatBits`). It allocates nothing once its scratch vectors are large enough.

### 4.4 Blended objects

Transparent items keep their back-to-front order exactly. **Only neighbours in that order share a draw**,
and only single-sided ones: a double-sided blended item draws its back faces, then its front faces, so
two of them in one draw would put the second's back faces over the first's front faces. A run also ends
where a particle batch is drawn between two items (`TransparentPass` merges meshes and particle emitters
by view depth); the batcher replays that merge with the particle batches' depths. Vulkan rasterizes the
instances of a draw in order, so a merged run blends exactly like separate draws. A field of panes of one
material, or a row of windows, becomes one draw; unrelated transparent objects stay separate.

---

## 5. Level of detail (`LODGroup`)

Unity's model: a `LODGroup` component lists levels from the most detailed down, each with the renderers it
shows and a **screen-relative height** threshold; every view shows at most one level of each group.

### 5.1 The component

```cpp
struct LODLevel { float ScreenRelativeHeight = 0.5f; std::vector<UUID> Renderers; };
struct LODGroupComponent
{
	static constexpr uint32_t MaxLevels = 8;
	std::vector<LODLevel> Levels;        // the most detailed first
	glm::vec3 LocalReferencePoint{ 0 };  // the object's centre, in the entity's space
	float Size = 1.0f;                   // the object's largest extent, in the entity's space
	int32_t ForceLOD = -1;               // -1: by size on screen
	uint64_t LevelsVersion;              // changes with Levels (not serialized; MarkLevelsChanged())
};
```

`Levels` is a reflected array of records (`ScreenRelativeHeight` 0 to 1, `Renderers`: entity references),
so scene files, prefabs, `Scene::Copy`, duplication (references inside the copied subtree are remapped),
JSON and Lua get it from the registration (`Renderer/LODGroupRegistration.cpp`). A level lists renderers
(entities with a `MeshRenderer` or `SkinnedMeshRenderer`) and **nested groups** (entities with a
`LODGroup`): a nested group picks among its own levels while the level that lists it shows, and is culled
while that level is hidden (a window with levels of its own inside a house's detailed level). Renderers no
level lists are not affected. `LevelsVersion` tells the renderer that `Levels` changed: the setter every
script, command and file goes through sets it; C++ that edits `Levels` in place calls `MarkLevelsChanged()`
(AGENTS.md).

### 5.2 Selection (`Renderer/LODSelection.h`)

For a view with camera position `p`, vertical field of view `fovY` (or orthographic half-height `o`):

```
s     = largest axis length of the group's world matrix (Unity's lossy scale)
h     = Size * s / (2 * |world(LocalReferencePoint) - p| * tan(fovY / 2))     perspective
h     = Size * s / (2 * o)                                                   orthographic
h    *= RenderSettings::LODBias
level = the first i with h >= Levels[i].ScreenRelativeHeight; none -> culled (nothing drawn)
level = max(level, min(MaximumLODLevel, count - 1))                          unless culled
ForceLOD >= 0 replaces all of this: that level, or culled when it is past the last level
```

Everything is a pure function of the camera, the group's world matrix and the settings: no time, no
hysteresis, so the same frame selects the same levels on every machine and in every test. A camera at the
reference point sees an infinite height (level 0); non-finite sizes and scales count as zero (only a
level with threshold 0 matches).

### 5.3 In the renderer

`RenderScene::Extract` selects the levels of every active group (`ActiveInHierarchy`) before it walks the
renderers, from **the view's own camera**: the Game view and the runtime from the main camera, the Scene
view from the editor camera. Inactive groups control nothing.

- **Flat lists.** `BuildLODCache` flattens the groups in the `LODGroup` storage's order: per group its
  handle, `LevelsVersion` and a range of levels; per level its threshold and a range of renderer entity
  handles; which listed entities are nested groups, and an order with enclosing groups first. Components
  are looked up by handle every frame (a sparse-set lookup), never cached as pointers, so a destroyed entity
  that moves others' components in their storages changes nothing. The arrays are rebuilt only when a
  change touches what they refer to (`IsLODCacheCurrent`): another scene (`Scene::GetInstanceID`), a LOD
  group added, replaced or removed (`GetLODGroupVersion`), an existing entity reparented
  (`GetParentVersion`), a group's `LevelsVersion`, or in the scene's **change log** of created and
  destroyed entities (`GetStructureChange`) a destroyed listed renderer or group, or a created entity whose
  ID a level lists but was missing. A game that spawns and destroys effects next to a forest of groups keeps
  them; a rebuild reuses its scratch arrays. A frame reads one contiguous array per kind and resolves no IDs.
- **Selection in the walk.** When every group lists only its own descendants, each at most once (what
  `_LOD<n>` models and `lod.setup` from names make), no separate pass runs: the hierarchy walk selects a
  group when it reaches it (`SelectLODInline`), with its world matrix at hand and before any of its
  renderers is visited; a group its enclosing group hid is culled there. Otherwise `SelectLODs` walks the
  storage alongside the flat groups (`groups->each()`) first. Both compute the height on screen from the
  component's `Size` and reference point and the world matrix, and the level from the flat thresholds
  (`LODSelection::ChooseLevel`), and give the same levels (a test compares them).
- **Nesting.** In the enclosing-first order (the walk's order, or a precomputed one for the separate pass),
  a group listed in a level its enclosing group does not show (or whose enclosing group is culled) is culled,
  which culls what it lists in turn. A cycle of listings is broken in storage order.
- **Marks** per entity index: hidden, or shown with a level. Each group shows its selected level's
  renderers, then hides every other level's; within one group a renderer listed in several levels shows
  when one of them is selected. **A renderer listed by two groups that are not nested draws only while
  both show it**, whatever their order (Unity warns about such renderers; the renderer logs once per
  renderer), so two levels of one object never draw at once. A mark carries the selection's stamp, so
  nothing is reset between frames and nothing is allocated once the arrays have grown. `LODHidden` counts
  the hidden renderers as they are marked.
- **Extraction** reads an entity's mark first: a hidden renderer with nothing else to extract (no light,
  text, sprite, particles or icon: those few entities are stamped once per extraction) and no children
  leaves after two array reads, before its info, transform, renderers or matrix check are looked at (an
  inactive entity costs more); a hidden skinned renderer keeps its skinned buffers, so switching levels
  never allocates GPU memory. Hidden renderers cost nothing in any pass.

- **Shadows** use the view's selection (as Unity does): shadow casters come from the same extraction. A
  distant object therefore casts the shadow of the level the camera sees, and a culled group casts none.
- **Picking and the outline** see the same draw items: clicking picks the level that is drawn.
- **Instancing**: each level is an ordinary renderer, so the instances of one level of many groups batch
  together (`DrawItem::LODLevel` is written into the instance record's flags for the LOD shading, not into
  the batch key).
- **Statistics**: `RenderSceneStats::LODGroups` (active groups) and `LODHidden` (renderers hidden),
  shown in the Game view overlay and `Graphics.stats` (`lodGroups`, `lodHidden`).

### 5.4 Models: `<name>_LOD<n>` nodes (`Asset/LODGroupSetup.h`)

Unity's import convention. When a model is instantiated (`ModelInstantiator`, for glTF and FBX alike), every
entity with **two or more children named `<anything>_LOD<n>` with different `n`** (`_lod` in any case, `n`
of one or two digits) gets a `LODGroup`: level `k` is the `k`-th distinct `n` in increasing order (past the
eighth, the rest join the last level, with a warning) and shows every renderer in the subtree of its
children (a level node with child meshes works; nodes with other names stay always visible, like a label or
a collider). A descendant that is a group, or has `_LOD<n>` children of its own, is listed as a **nested
group** instead of its subtree: `House_LOD0 { Walls, Window { Window_LOD0, Window_LOD1 } }` lists Walls
and Window, and the window's group picks its level only while the house shows level 0. Scene roots of a file count as children of the model's root
entity. Thresholds default to 0.5, 0.25, 0.125, ... halving, with the last level at 0.01; `Size` and
`LocalReferencePoint` come from the levels' mesh bounds (`RecalculateBounds`). The editor's `lod.setup`
applies the same rule to any entity. Nothing is stored in the import cache: the group is built from the
node names each time a model is instantiated, so no importer version changes.

### 5.5 Tools

- **Inspector**: the generic fields plus a Unity-like bar with one coloured cell per level (widths from the
  thresholds), the culled range, a marker for the level the main camera shows now, and a **Recalculate
  Bounds** button (`lod.recalculateBounds`, undoable).
- **Scene view shading "LOD Levels"** (`view.setOptions {"shading": "lodLevels"}`, `RenderDebugView::LODLevel`): every
  mesh in its level's colour (0 green, 1 yellow, 2 orange, 3 red, 4 purple, 5 blue, 6 cyan, 7 white;
  grey for meshes of no group), with simple lighting so shapes stay readable. The Inspector bar uses the
  same colours.
- **Commands**: `lod.setup` (from `_LOD<n>` children or explicit levels; replaces an existing group;
  undoable), `lod.recalculateBounds`, `lod.state` (the level each group shows from the main camera, its
  biased screen-relative height, the camera and the bias); the fields change with `component.set`.
- **Lua**: `entity:GetComponent("LODGroup")` with `levels`, `localReferencePoint`, `size`, `forceLOD`,
  `GetCurrentLOD()` (the level the main camera shows with the current settings, enclosing groups among the
  entity's ancestors included: `LODSelection::EffectiveLevel`; -1 for none) and
  `RecalculateBounds()`; `Graphics.lodBias`, `Graphics.maximumLODLevel`.
- **C#**: `LODGroup` (`ForceLOD`, `Size`, `LevelCount`, `CurrentLOD`, `RecalculateBounds()`,
  `LODGroup.Of(entity)`).

### 5.6 Not done: cross-fading

Switching levels pops. Unity's optional dithered cross-fade draws both levels during a transition with
complementary dither masks. It needs per-group transition state per view (the previous level and a fade
timer, which makes selection depend on time and frame history), both levels in the depth prepass and the
shadow maps, and a dither term in every surface shader's discard path (a change to the `Surface.hlsli`
contract). It is listed in the Roadmap's Known gaps; `LODBias` and well-chosen thresholds keep pops at
distances where they are hard to see.

---

## 6. Settings, statistics and tools

- **`RenderSettings`** (`Renderer/RenderSettings.h`, `Renderer::Get/SetRenderSettings`): process-wide
  quality settings every SceneRenderer applies, like Unity's `QualitySettings`. `Instancing` (default on)
  is the debug switch; `LODBias` (0.01 to 100, default 1) multiplies every group's height on screen;
  `MaximumLODLevel` (0 to 7, default 0) is the most detailed level drawn. `SetRenderSettings` clamps (a
  NaN bias keeps the old one). Lua: `Graphics.instancing`, `Graphics.lodBias`, `Graphics.maximumLODLevel`
  (out-of-range values raise).
- **The project's `Rendering` section** (`.mproj`: `Instancing`, `LODBias`, `MaximumLODLevel`; validated on
  load; Project Settings → Rendering; `project.setSettings`) is what every run starts from:
  `Engine::ApplyProjectRenderSettings` applies it when a project opens, when the editor changes or undoes
  the settings, and when play mode stops (so a game script's `Graphics.*` changes end with play mode).
- **`SceneRendererStats`**: `DrawCalls` (outside the shadow maps, as before), `ShadowDrawCalls`,
  `Batches` (mesh draws of every pass), `Instances` (the instances they drew: the mesh draw calls the
  frame would take without instancing), `Triangles` (every instance in every pass), `Instancing`, and the
  scene counts (`Scene.Renderables`, `Scene.Visible`, `Scene.LODGroups`, `Scene.LODHidden`).
- A renderer created with `SceneRendererSpecification::GameView` (the runtime, the editor's Game view)
  publishes its statistics after each frame (`Renderer::GetGameStats`); Lua reads them as
  `Graphics.stats` (`GraphicsStats`).
- The editor's Game view statistics overlay shows draw calls, shadow draw calls, batches, instances,
  triangles, visible objects and LOD groups; the `view.getStats` command renders the Scene or Game view and returns
  the same numbers.

---

## 7. Measurements

The benchmark is the review's: a Release runtime in a 1920 × 1080 window with VSync off and shadows on
(one directional light with four cascades and a sky light), N static cubes on a grid, frame times averaged
over 300 frames after 120 warm-up frames. Machine: Intel Core i7-11700K, NVIDIA GeForce RTX 3090 Ti,
Windows 11, driver Vulkan 1.4.341. A script spawns the cubes (`Builtin/Cube`, one default material, two
metres apart) at start; the camera sees all of them.

| Cubes | Before (main, 806ffc2) | After stage 1 | Speed-up | Instancing off (same build) |
|---|---|---|---|---|
| 10,000 | 11.06 ms (90 fps) | 3.22 ms (311 fps) | 3.4× | 8.37 ms (119 fps) |
| 50,000 | 57.36 ms (17.4 fps) | 15.03 ms (67 fps) | 3.8× | 35.42 ms (28 fps) |

Medians of three runs (before: two runs, 11.06/11.37 and 57.36/57.18 ms). Another agent's builds and tests
shared the machine during the runs, so single runs vary by about 10 %. "Instancing off" keeps the scene-side
improvements of §2 and draws every cube separately: instanced drawing accounts for 2.6× at 10,000 cubes and
2.4× at 50,000 on top of them. At 50,000 cubes the frame is now CPU-bound in the scene walks (extraction about
7 ms, transforms about 6 ms) rather than in draw submission. The final branch (with LOD and main's gameplay
merged) measures 2.80 and 14.06 ms: a scene without LOD groups skips the selection.

**LOD: the InstancingDemo field** (`Projects/InstancingDemo/Assets/Scenes/Benchmark.scene` at 1920 × 1080,
the same conditions, nothing else running): N trees and rocks, each a group of three levels (Tree 664 / 92 /
18 triangles, Rock 320 / 80 / 20; four entities per object; the last level ends at 1 % of the view height,
Unity's default culled range), the camera standing still inside the field. "No LOD" removes every group at
start and keeps LOD 0 (the other levels inactive). Medians of three runs:

| Objects | Instancing + LOD | Instancing, no LOD | LOD, no instancing | Neither |
|---|---|---|---|---|
| 10,000 | 7.95 ms, 0.79 M triangles | 7.84 ms, 9.3 M triangles | 12.71 ms | 13.40 ms |
| 50,000 | 31.93 ms, 0.95 M triangles | 38.79 ms, 22.9 M triangles | 40.56 ms | 54.11 ms |

Instancing gives 1.6–1.7× at 10,000 objects and 1.3–1.4× at 50,000 (draws fall from 26,000–69,000 to
20–48). LOD cuts the triangles 12× and 24×. **The frames are CPU-bound on this machine** (the RTX 3090 Ti draws
23 M triangles in four cascades and the main view with time to spare), so what LOD costs and saves on the CPU
decides: at 50,000 objects the culled distant objects leave 41,000 instances of 69,000 and the frame is 18 %
faster; at 10,000 few are culled (25,500 of 28,000) and LOD is level with no LOD (0.11 ms, 1.4 %, inside the
runs' spread of 0.5 ms).

What made the difference (profiled at 10,000 groups): the first version resolved every renderer's ID and read
every level's vectors each frame and walked the hidden renderers like visible ones, 1.7 ms of selection and
extraction. The groups are now flat arrays rebuilt only on structural changes; when groups list only their
descendants (models, `lod.setup`) the walk selects each group as it reaches it, with its matrix at hand;
marks carry a stamp instead of being reset; and a hidden leaf renderer leaves the walk after two array reads.
What remains (about 0.3 ms at 10,000) is the selection math and the walk over the hidden levels' entities,
which an inactive entity costs too. The 50,000-object field (200,000 entities) is dominated by the scene
walks shared by both (world transforms three times a frame, extraction).

**Spawning next to LOD groups** (the Benchmark's `churn`: one unrelated entity created and one destroyed every
frame, as effects or projectiles do). When any creation or destruction rebuilt the flattened groups, it cost
4.5 ms at 10,000 objects and 40 ms at 50,000 (12.23 and 71.84 ms against 7.76 and 31.84 without spawning).
With the scene's change log and lookups by handle the groups are kept, and spawning costs the same with LOD
as without (medians of three):

| Objects | LOD | LOD, spawning | No LOD | No LOD, spawning |
|---|---|---|---|---|
| 10,000 | 7.90 ms | 9.63 ms | 7.36 ms | 9.50 ms |
| 50,000 | 32.00 ms | 47.54 ms | 39.02 ms | 53.56 ms |

What spawning still costs (2 ms at 10,000, 15 ms at 50,000, with or without LOD) is the scene's: a created
entity changes the hierarchy, and the cached hierarchy order of 40,000 or 200,000 entities is rebuilt
(`Scene::GetHierarchyOrder`). Making that incremental is a Roadmap Known gap.

---

## 8. Tests

- `Renderer/InstanceBatchingTests.cpp` (CPU): the radix sort against `std::stable_sort`, float key order,
  what may share a draw in each pass, instance data, forward and depth order, transparent runs (double-sided
  items, particles between items), shadow views, the outline, and that a rebuilt frame gives the same
  batches without growing its buffers.
- `Renderer/GpuInstancingTests.cpp` (GPU): instanced and separate draws give byte-identical images for a
  scene of opaque, masked, mirrored, blended and shadowed objects (sun, spot and point shadows), and for
  surface-shader materials (one varying per instance origin, one masked); picking and the selection outline
  of instanced objects; exact statistics of a known scene with and without instancing; the game view's
  published statistics; the instance buffers growing past their first capacity with the same image; a frame
  over the instance buffer limit skipped and reported once, and the next that fits drawing the same image.
- `Scene/SceneTests.cpp`: the cached hierarchy order follows every kind of change (including direct writes
  of children and an entity recreated with an old ID); world transforms are kept and recomputed exactly
  when they should be.
- `Editor/ViewportCommandTests.cpp`: `view.getStats`. `Lua/Rendering/Graphics.test.lua`: the Lua API.
- `Renderer/LODTests.cpp` (CPU): the screen-relative height at known distances, fields of view, scales and
  orthographic sizes; levels by height, the culled level, the bias, `MaximumLODLevel` and `ForceLOD`; the
  settings' clamping; extraction (levels per camera, culled groups, unlisted renderers, inactive groups,
  two unrelated groups sharing a renderer in either order, hidden skinned renderers keeping their
  instance, a hidden renderer's light); nested groups at three distances (both setup orders, a culled
  enclosing group) and a nested glTF model (`nested_lod.gltf`) never drawing two window levels; the walk's
  selection against the separate pass; the flattened groups following the Levels setter, groups added,
  removed and replaced and renderers destroyed and re-created; `_LOD<n>` name parsing, more than eight
  levels; bounds; copies remapping their renderers; `_LOD<n>` nodes of the synthetic `lod_levels.gltf` and `lod_levels.fbx` becoming groups.
- `Renderer/GpuInstancingTests.cpp`: each view draws the level its camera sees (colours at known distances,
  the culled level, the bias) and the LOD Levels shading.
- `Editor/LODCommandTests.cpp`: `lod.setup` (names, nested groups, explicit levels, undo, errors), `lod.recalculateBounds`,
  `lod.state`, and the project's Rendering settings (validation, saving, play mode, undo).
  `Scene/SerializerTests.cpp`: the component and the project section round-trip; invalid values are refused.
- `Lua/Rendering/LODGroup.test.lua`, the FeatureTest's `LODGroup` suite (an entity of the scene file) and
  `Plugins/PluginLifecycleTests.cpp` (the C# wrapper).
- `Projects/InstancingDemo`'s self-test (the "Sample games" suite): 1,500 objects from prefabs of `_LOD<n>`
  models, every group's levels, the levels the nearest and farthest objects show, and with a GPU the
  statistics with and without instancing and at LOD bias 100.
- `Renderer/InstancingBenchmarkTests.cpp`: opt-in benchmarks (`--no-skip --test-case="Instancing benchmark*"`).

---

## 9. Limits and rejected alternatives

- **One record per draw item.** A renderer with several submeshes writes one instance record per
  submesh. Sharing a record per entity would save memory for multi-material meshes only.
- **No GPU culling or indirect draws.** Culling stays on the CPU per instance (the batches only hold
  visible instances), which keeps picking, statistics and determinism simple; GPU-driven culling would
  remove the per-instance CPU cost entirely and is the next step for scenes far beyond 50,000 objects.
- **Duplicating instance data per pass** (no index list) was rejected: four shadow cascades would copy
  every record four more times (16 MB per frame at 50,000 objects instead of about 1.2 MB of indices).
- **Batching non-adjacent transparent items** would reorder blending; only neighbours share a draw.
- **LOD: no cross-fade** (§5.6) and **no automatic LOD generation** at import: models bring their own
  `_LOD<n>` meshes. Generating simplified levels (meshoptimizer) is a Roadmap Known gap.
- **LOD's CPU cost** (§7): selection runs per group and view on the main thread, and hidden levels are still
  entities in the hierarchy walk (two array reads each). Parallel selection or GPU-driven LOD with indirect
  draws would remove what remains; neither pays at these sizes.
- **LOD selection per view, not per shadow view**: a shadow map shows the level its camera's view selected.
  Selecting from the light would change shadows when only the camera moves closer and would need a second
  extraction per light.
