---
name: navigation
description: Work with Melaphyre's navigation (Recast & Detour) - NavMeshSurface baking into .navmesh assets, NavMeshAgents (Detour crowd: paths, steering, avoidance, SetDestination/Stop/Warp, hasPath/remainingDistance/isStopped/velocity), NavMesh.FindPath/Raycast/SamplePosition in Lua and C#, the navigation.* commands and overlay - and test it. Use when a game needs enemies or NPCs that walk to places, or when anything under Melaphyre/src/Melaphyre/Navigation changes.
---

# Navigation

Design: `Docs/Design/Navigation.md` (read §3 before touching navmesh bytes). Contract: `Docs/Architecture.md`
§4.23. Recast & Detour 1.6.0 are vendored in `Melaphyre/vendor/recastnavigation` (private to the module).

## Make enemies walk (editor commands)

```
component.add {"entities": ["Level"], "component": "NavMeshSurface", "values": {"CollectChildrenOnly": true}}
navigation.bake {"entity": "Level"}          // writes Assets/Scenes/<Scene>.navmesh, assigns it; then scene.save
component.add {"entities": ["Enemy"], "component": "NavMeshAgent", "values": {"Speed": 4, "StoppingDistance": 1.5}}
view.setOptions {"navigation": true}          // cyan navmesh outlines, yellow agent paths in play mode
play.start / navigation.info / navigation.findPath {"from": [..], "to": [..]}
```

- Bakes use static geometry only: colliders (or MeshRenderers with `UseGeometry: RenderMeshes`) without a
  Rigidbody, CharacterController or NavMeshAgent on or above them. Re-bake after moving static level pieces.
- Agent size: the surface's `AgentRadius/AgentHeight/MaxSlope/StepHeight`; `VoxelSize` 0 = radius / 3.
  "spans N x N voxels" errors: raise `VoxelSize` or bake less (`CollectChildrenOnly`, `IncludeLayers`).
- One navmesh per scene: agents use the first baked surface.

## Scripts

```lua
local agent = self.entity:GetComponent("NavMeshAgent")
agent:SetDestination(target)           -- false: nothing walkable near target
if not agent.hasPath then ... end      -- arrived (within stoppingDistance) or stopped
agent.isStopped = true                 -- pause, keep the path; agent:Stop() drops it; agent:Warp(p) jumps
local path, complete = NavMesh.FindPath(a, b)
local hit = NavMesh.Raycast(a, b)      -- walkable line of sight: hit.hit, hit.position, hit.normal
local p = NavMesh.SamplePosition(point, 2)
```

C#: `NavMesh.SetDestination(entity, point)`, `NavMesh.GetAgent(entity)` (state record), `NavMesh.FindPath`.
CharacterController agents: `updatePosition = false`, then `controller:Move(agent.velocity * dt)`.

## Code map

| File | What |
|------|------|
| `Navigation/NavigationComponents.h`, `NavigationComponentRegistration.cpp` | The two components, agent methods |
| `Navigation/NavMeshBuilder.*` | Geometry collection and the Recast pipeline (`BakeNavMesh`) |
| `Navigation/NavMeshData.*` | The asset, file format, `ValidateNavMeshTile` (the only gate to Detour) |
| `Navigation/NavMeshImporter.*` | `.navmesh` importer (reads through `ImportContext::ReadFile`) |
| `Navigation/NavMeshQuery.*` | Detour navmesh + query wrapper; assertion hooks |
| `Navigation/NavigationSystem.*` | The scene system: surface loading, crowd, write-back |
| `Scripting/Lua/Bindings/NavigationBindings.cpp`, `Plugins/PluginEngineFunctions.cpp`, `Melaphyre-ScriptCore/Source/NavMesh.cs` | Lua and C# |
| `Melaphyre-Editor/src/Commands/Builtin/NavigationCommands.cpp`, `Panels/InspectorPanel.cpp` (`DrawNavMeshControls`) | Editor |

## Tests

`Melaphyre-Tests/src/Navigation/NavigationTests.cpp` (bakes from colliders in a `Scene`, a memory asset via
`AssetManager::AddMemoryAsset`, then `scene.OnRuntimeStart()` and 1/60 s `OnUpdateRuntime` frames),
`Lua/Navigation/NavMesh.test.lua` (`Test.BakeNavMesh(entity)` bakes a surface into a memory asset), editor
`NavigationCommandTests.cpp`, the C# plugin test, and the FeatureTest `Navigation` suite
(`Assets/Scenes/FeatureTest.navmesh`; re-bake it with a headless editor batch running `navigation.bake`
after changing the Nav Level).

- Anything that reads navmesh bytes must go through `ValidateNavMeshTile`; add a corruption case to the file
  test for every new field.
- Agents are deterministic (UUID order); compare whole runs, never with timing.
- Tests fail on Recast/Detour assertions (`GetNavigationAssertFailureCount`).
