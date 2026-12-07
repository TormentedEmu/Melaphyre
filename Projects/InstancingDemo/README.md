# Instancing Demo

A field of thousands of trees and rocks for Melaphyre's instanced drawing and level of detail
(Docs/Design/Instancing.md). Every object is a prefab of a model with three levels of detail; the renderer
draws each level of every object that shares it in a few instanced draws, and every object shows the level
its size on screen picks.

| Key | What |
|-----|------|
| I | instanced drawing on or off: the same image, one draw call per object when off |
| B | the LOD bias: 1, 2, 0.5, then 100 (every object at its most detailed level) |
| Space | pause the camera's flight around the field |
| A / D | turn the camera by hand |

The text in the top left shows the frame rate and the renderer's statistics of the last frame
(`Graphics.stats`): draw calls, instanced batches and the instances they drew, triangles, LOD groups and
the renderers they hide.

![The field](Screenshots/Field_1280x720.png)

The editor's Scene view with the "LOD Levels" shading (green LOD 0, yellow LOD 1, orange LOD 2):

![LOD levels](Screenshots/LODLevels_SceneView.png)

(The screenshots come from the headless editor, which steps the game at a fixed 60 frames per second, so
the frame rate shown there is that step.)

## How it is made

- `Tools/GenerateModels.py` writes `Assets/Models/Tree.gltf` and `Rock.gltf` (no third-party assets): each
  has three meshes as the scene's root nodes `<Name>_LOD0`, `_LOD1` and `_LOD2` (Tree 664, 92 and 18
  triangles; Rock 320, 80 and 20). Instantiating such a model gives its root entity a `LODGroup` (Unity's
  naming convention, glTF and FBX alike). The prefabs' thresholds: trees 12 %, 4 % and 1 % of the view
  height, rocks 5 %, 2 % and 1 %; below 1 % (Unity's default culled range) an object is not drawn.
- `Tools/Setup.json` is an editor batch (the editor's command layer) that makes the prefabs, with their own
  LOD thresholds (`lod.setup`), and the three scenes:

  ```sh
  Melaphyre-Editor --project Projects/InstancingDemo --headless --exec Projects/InstancingDemo/Tools/Setup.json
  ```

- `Assets/Scripts/Field.lua` spawns the field from the prefabs on a jittered grid (deterministic: a seed),
  `Orbit.lua` flies the camera, `Hud.lua` shows the statistics and handles the keys.

## Run it

Open the project in the editor and press Play, or

```sh
Melaphyre-Runtime --project Projects/InstancingDemo/InstancingDemo.mproj
```

The project turns VSync off (`Player.VSync`) so the frame rate shows what the renderer can do.

Self-test (the "Sample games" suite of `Scripts/test.py` and CTest): 1,500 objects, the camera standing
still; checks every LOD group, the levels the nearest and farthest objects show, and (with a GPU) the
statistics with and without instancing and at LOD bias 100.

```sh
Melaphyre-Runtime --project Projects/InstancingDemo/InstancingDemo.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
```

Benchmark: `Assets/Scenes/Benchmark.scene` (10,000 objects, the camera standing still) logs one `BENCH`
line with the average frame time after 120 warm-up frames and quits. Change the Field's `count` and the
Benchmark's `instancing`, `lodGroups` (false removes every LOD group and keeps LOD 0: the field without
LOD) and `churn` (one unrelated entity created and one destroyed every frame) properties to compare;
results are in Docs/Design/Instancing.md §7.

```sh
Melaphyre-Runtime --project Projects/InstancingDemo/InstancingDemo.mproj --scene Assets/Scenes/Benchmark.scene
```
