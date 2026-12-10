---
name: editor-control
description: Drive the Melaphyre editor through its command layer - MCP tools (Claude Code), the `melaphyre` CLI, JSON-RPC, or --exec batch files - to create projects, edit scenes, entities, components, assets, materials, prefabs and settings, write and attach Lua scripts, play-test with injected input, read logs and take screenshots. Use whenever a task changes or inspects a Melaphyre project.
---

# Drive the editor

Every editor operation is a command (`family.action`, about 100 of them). The full reference with
schemas is `Docs/EditorCommands.md` (generated); `editor.describe {"name": ...}` shows one command
live. The same commands are reachable four ways:

| Transport | Use it for | Command `entity.create` is |
|-----------|-----------|----------------------------|
| MCP (Claude Code) | agents: the `melaphyre` server in `.mcp.json` | tool `entity_create` (`mcp__melaphyre__entity_create`) |
| CLI | shells and scripts | `python Scripts/melaphyre.py call entity.create name=Player` |
| Batch file | repeatable setups | a step `{"method": "entity.create", "params": {...}}` |
| JSON-RPC | tests, other tools | method `entity.create` on the editor's socket |

## 1. Start

- Build first (`python Scripts/build.py`); the CLI and MCP find the newest `build/*/bin/*/`.
  `.mcp.json` runs `python`; where only `python3` exists (many Linux/macOS setups) set
  `MELAPHYRE_PYTHON=python3`.
- MCP: call `project_create {path, template}` (template `3DStarter`: camera, light, sky,
  post-processing; `3DPlatformer`: a small playable level; `Empty`) or `project_open {path}`. Relative paths start at the repository root. The
  server starts a headless editor that lives as long as the MCP session.
- CLI: a new project needs no `--project`: `python Scripts/melaphyre.py new Games/Dodger [--template
  3DPlatformer|Empty] [--name "Dodger"]` (or `call project.create path=Games/Dodger`; paths relative to the working
  directory) creates it and starts its headless editor; `call project.open path=<dir>` attaches to an
  existing one. Then `melaphyre call ... --project <dir>` (or run inside the project folder) starts a
  headless editor when none runs (it exits after 15 minutes without requests); `melaphyre start`
  starts one explicitly, `melaphyre status` shows it (it never starts one: exit 3 when none runs),
  `melaphyre stop [--save all] [--force]` ends it.
- One editor per project (`Library/EditorLock`). A windowed editor serves the same commands, so the
  CLI and MCP work against it too. Its session is `Library/EditorSession.json`; its output (headless,
  started by the CLI) is `Library/Logs/EditorHeadless.log`.

## 2. The working loop

1. **Inspect**: `editor.info`, `scene.get` (hierarchy; `components: "values"` for everything),
   `entity.find {name: "Enemy*"}`, `entity.get`, `component.list {name: "Light"}` (fields, types,
   defaults, enum names), `asset.list`, `lua.api {namespace: "Input"}`.
2. **Change** with the smallest command, or several in one `editor.batch` (one undo step).
3. **Verify**: read results (every mutation returns the new state), `entity.get`, `log.read`.
4. **Save**: `scene.save` (`{"path": "Assets/Scenes/Level1.scene"}` the first time). Nothing is saved
   automatically; `scene.info.dirty` tells.

## 3. References and values

- Parameter names follow one rule: `path` is where something **new** is made or written
  (`material.create {path}`, `asset.write {path}`, `scene.save {path}`, `prefab.create {path}`); something
  that **exists** is named after its kind: `asset` (`asset.info`, `asset.read`, `asset.duplicate`),
  `material` (`material.set`, `material.assign`), `controller` (`animation.addState`, ...), `prefab`,
  `script`, `entity`/`entities`, `component`. Animated characters: the `animation` skill.
  Where a command aims at an entity or a place, `target` is an entity and `point` a world position
  (`entity.lookAt {"entity": "Turret", "target": "Player"}` or `{"point": [0, 1, 0]}`).
  `editor.describe {"name": ...}` shows the exact names.
- Entities: the id string from results (`"1795385630925148461"`, always works), an absolute path
  (`"/Level/Player"`) or a unique name (`"Player"`). Ambiguous names fail with `AmbiguousReference`
  and list candidates; names cannot contain `/`, and names made of digits need the id.
- Project files outside `Assets/` (README.md, `Screenshots/` from `view.screenshot`) are files too:
  `asset.list {"folder": "."}` (the project folder) or `{"folder": "Screenshots"}`, `asset.read`, `asset.write`,
  `asset.delete`. Never reachable: `Library/` and the project file (`ProtectedPath`).
- Assets: `"Assets/Materials/Red.mat"` (case-sensitive), `"Builtin/Cube"` (also Sphere, Plane, Quad,
  Cylinder, Capsule, Cone, Torus, DefaultMaterial, DefaultSky, ...), a sub-asset
  `"Assets/Models/Ship.glb#Mesh0"`, or a handle string.
- **Background imports** (windowed editor only): after writing, importing or re-importing files, or
  changing import settings, call `asset.waitForImports {"timeout": 120}` before reading anything that
  depends on the imported data; `asset.importStatus` shows what is in flight. `view.screenshot` waits
  by itself. `asset.cache` / `asset.clearCache` report and empty `Library/ImportCache`.
- Values: vectors `[x, y, z]`; rotations Euler degrees `[x, y, z]` (or a quaternion `[x, y, z, w]`);
  colors `[r, g, b, a]` or `"#RRGGBB"`; enums by name (`"Spot"`, case-insensitive); component fields
  PascalCase (`Intensity`, `BackgroundColor`); entity fields take an entity reference, asset fields an
  asset reference or `null`. Out-of-range numbers are clamped (the result shows the stored value).
- Forward is -Z; +Y is up; one unit is one metre.

## 4. Common recipes

```jsonc
// An entity from a preset with component values (presets: Empty, Cube, Sphere, Capsule, Cylinder,
// Plane, Quad, Cone, Torus, Camera, DirectionalLight, PointLight, SpotLight, SkyLight, Fog, AudioSource,
// AudioListener, TextScreen, TextWorld, PostProcess, Sprite, ParticleSystem)
entity.create {"name": "Crate", "preset": "Cube", "position": [0, 5, 0], "components": {"Rigidbody": {"Mass": 2}}}
component.set {"entities": ["Crate"], "component": "BoxCollider", "values": {"Restitution": 0.6}}
component.setField {"entities": ["Crate"], "component": "Transform", "field": "Translation/1", "value": 3}
entity.setParent {"entities": ["Crate"], "parent": "/Level"}
entity.setParent {"entities": ["A", "B"], "parent": null, "siblingIndex": 0}   // a block, in this order, before the first root that stays
material.create {"path": "Assets/Materials/Wood.mat", "values": {"BaseColor": "#8B5A2B", "Roughness": 0.8}}
material.assign {"entities": ["Crate"], "material": "Assets/Materials/Wood.mat"}
prefab.create {"entity": "Crate", "path": "Assets/Prefabs/Crate.prefab"}
prefab.instantiate {"prefab": "Assets/Prefabs/Crate.prefab", "position": [2, 5, 0]}
prefab.apply {"instance": "Crate"}              // change one, then: every instance follows, except its own values
project.setSettings {"settings": {"Player": {"Width": 800, "Height": 600}, "Tags": ["Untagged", "Enemy"]}}
hdri.apply {"id": "kloofendal_48d_partly_cloudy_puresky"}   // Poly Haven sky (downloads with curl)
```

Particle effects (the `particles` skill has the recipes): edit mode previews them without changing the scene.

```jsonc
entity.create {"name": "Sparks", "preset": "ParticleSystem", "components": {"ParticleSystem": {"RateOverTime": 40, "BlendMode": "Additive"}}}
particles.restart {"entities": ["Sparks"], "time": 1.0, "paused": true}   // a deterministic moment for view.screenshot
particles.state {"entities": ["Sparks"]}                                   // playing, count, time, world bounds
```

Game UI (canvases; the `game-ui` skill has the recipes):

```jsonc
ui.create {"kind": "Button", "text": "Play", "name": "Play Button"}        // into the first canvas (made when missing)
ui.create {"kind": "Slider", "parent": "/Canvas/Settings", "minValue": 0, "maxValue": 1, "value": 0.8}
ui.setAnchors {"entities": ["Health Bar"], "preset": "TopLeft", "setPivot": true, "setPosition": true}
ui.setRect {"entities": ["Play Button"], "y": 120, "width": 400, "height": 80}  // left/top/right/bottom for stretched axes
ui.layout {"width": 3840, "height": 2160}                 // every element's screen rect at a resolution
```

Scripts (see the `write-lua-scripts` skill for the language side):

```jsonc
asset.write {"path": "Assets/Scripts/Spinner.lua", "content": "local Spinner = {}\nSpinner.Properties = { speed = 90.0 }\nfunction Spinner:OnUpdate(dt)\n\tself.transform:Rotate(Vec3(0, self.speed * dt, 0))\nend\nreturn Spinner\n"}
lua.check {"script": "Assets/Scripts/Spinner.lua"}          // syntax, load errors, warnings (API typos), kind, properties
// modules for require may return anything (a table of functions, a function, a value): ok, kind "module";
// lua.attach needs a behaviour (a table; `attachable` says whether lua.attach accepts the script)
lua.attach {"entities": ["Crate"], "script": "Assets/Scripts/Spinner.lua", "properties": {"speed": 45}}
lua.setProperty {"entities": ["Crate"], "script": "Assets/Scripts/Spinner.lua", "property": "speed", "value": 180}
// a script attached twice: "index" picks the entry (0-based, among the entity's Scripts) for lua.setProperty and lua.detach
lua.exec {"code": "return #Scene.GetRootEntities()"}       // edit-mode Lua (undoable); results come back as JSON
```

Batches chain results with `"${<id>.<path>}"`:

```json
{"steps": [
  {"id": "level", "method": "entity.create", "params": {"name": "Level"}},
  {"id": "floor", "method": "entity.create", "params": {"name": "Floor", "preset": "Plane", "scale": [10, 1, 10], "parent": "${level.id}"}},
  {"id": "ball", "method": "entity.create", "params": {"name": "Ball", "preset": "Sphere", "position": [0, 4, 0], "parent": "${level.id}"}},
  {"method": "component.add", "params": {"entities": ["${ball.id}"], "component": "Rigidbody"}},
  {"method": "scene.save", "params": {"path": "Assets/Scenes/Ball.scene"}}
]}
```

Children inherit their parent's scale, colliders included: a ball parented to the 10x-scaled floor
would get a 5 m collider. Keep scaled meshes as leaves and group under unscaled empties.

`editor.batch` is atomic by default (all or nothing, one undo step; it refuses steps that switch the
project, scene or play state). `"atomic": false` runs steps one by one (needed for `project.create`,
`scene.open`, `play.*`) and stops at the first failure unless `"continueOnError": true`. Batch files
add `"fileVersion": 1` and run with `melaphyre batch setup.json` or
`Melaphyre-Editor --project <dir> --headless --exec setup.json --exec-output result.json` (exit 0 when
every step succeeded).

## 5. Play-test deterministically

```jsonc
play.start {"paused": true}                     // a copy of the scene; edits now are transient; no frame ran yet
play.step {"frames": 1}                         // OnStart runs in the first frame: now its fields exist
lua.exec {"code": "return Scene.FindEntityByName('Player'):GetScript('Player').score"}   // 0, not nil
input.sequence {"events": [{"frame": 0, "type": "key", "key": "D", "action": "press"},
                           {"frame": 30, "type": "key", "key": "D", "action": "release"},
                           {"frame": 30, "type": "key", "key": "Space"}], "step": true}
play.step {"frames": 60}                        // exactly 60 frames of 1/60 s
play.wait {"until": "Scene.FindEntityByName('Ball').transform.position.y < 0.6", "timeoutSeconds": 10}  // landed: satisfied, frames
entity.get {"entity": "Player"}                 // state now (world transform, components)
lua.exec {"code": "return Scene.FindEntityByName('Player'):GetScript('Player').score"}
log.read {"since": <latestSeq before the run>, "levels": ["warn", "error"]}
play.stop                                       // the edit scene is exactly as before play.start
```

- The order matters: `play.start` runs `OnCreate` and `OnEnable`; `OnStart` runs at the start of the
  first frame. A paused session has run no frame, so fields a behaviour sets in `OnStart` are nil
  until a `play.step` (or `play.wait`, `input.sequence` with `step`) ran one: reading them first gives
  nil, and comparing that fails with "attempt to compare number with nil". `play.wait`'s `until` is
  evaluated after each frame, so it never sees the state before `OnStart`.

- `input.key {key, action: press|release|tap, frames, delay}`; also `input.mouseButton`,
  `input.mouseMove {x, y}` (Game-view pixels from the top left), `input.scroll`,
  `input.gamepad {button|axis}`, `input.state`, `input.clear`. Events apply at the next frame (+
  `delay`); results say at which play frame (`play.state.frame`).
- Navigation (the `navigation` skill): add a `NavMeshSurface` to the level root, `navigation.bake`, then
  `scene.save`; `NavMeshAgent`s walk with `component.call {"method": "SetDestination", "args": [[x, y, z]]}`;
  `navigation.info` shows surfaces and, in play mode, agents.
- Joints (the `physics` skill): `joints.create {entity, type: "Hinge", anchor: [x,y,z], axis: [x,y,z],
  connectedBody?, values: {UseLimits: true, MaxAngle: 90}}` places a joint from world positions on an
  entity with a Rigidbody; `joints.list` shows every joint (in play mode with `connected`, `force`,
  `angle`/`position`).
- Input actions (the `input` skill): edit them with `inputActions.setAction {map, action}`,
  `inputActions.removeAction`, `inputActions.setMap`, `inputActions.get` (edit mode; or the whole `Input`
  section with `project.setSettings`); in play mode read every action's value after a `play.step` with
  `inputActions.state`, enable maps or run an interactive rebind with `inputActions.control {rebind:
  {action, slot}}` (then inject the new key and step), and set a player override with
  `inputActions.override {action, slot, path}`.
- `Application.Quit(code)` in a script stops play mode; `play.wait` and `play.step` then answer with `ended`
  (`reason`, `exitCode`, `time`). Simulate mode (`"mode": "simulate"`) runs
  physics without scripts.
- Script errors do not stop the game: they are logged with file:line and a traceback; read them with
  `log.read {"levels": ["error"]}` after each run. To see why a script misbehaves, stop it at a line and
  inspect it: breakpoints, `debug.continue {"wait": {"frames": 600}}`, `debug.variables`, `debug.evaluate`,
  stepping (the `lua-debugging` skill).
- `play.step`/`play.wait` run frames back to back (fixed steps, nothing rendered) as fast as the game
  simulates; long waits on big games are much faster with a Release editor
  (`python Scripts/build.py --config Release`; `Scripts/melaphyre.py` and the MCP server take the Release
  build when it is as new as the newest, else the newest: `MELAPHYRE_CONFIG=Release` or `MELAPHYRE_CLI`
  choose one; `editor.info.buildConfiguration` says which answers).

### Multiplayer in Play mode

```jsonc
play.start {"paused": true}
network.start {"mode": "server", "port": 0, "address": "127.0.0.1"}   // or "host"; port 0: a free one (in the result)
network.launchClient {}                         // a headless game process joins (pid, logFile); ends at play.stop
play.wait {"until": "#Network.GetPeers() == 1", "timeoutSeconds": 3600}  // game time races ahead of the process starting
network.status {}                               // state, port, peers with rtt/loss/bytes, lastDisconnect
network.disconnect {}                           // or play.stop
```

Sessions belong to the play scene (the `networking` skill). The default address (`Network.BindAddress`,
127.0.0.1) keeps them to this machine; `0.0.0.0` accepts other machines and may raise a firewall prompt. `play.wait` runs frames back
to back, so seconds of game time pass while the client process starts: bound such waits generously (the
handshake deadline and rate limits run on real time, so they are not hit early). A paused Play mode
keeps the session: the editor answers the peers between commands, and what they send waits for the
next frame. The client's log is `logFile` (`Library/Logs/NetworkClient-*.log`); it ends by itself when
the session ends.

## 6. Screenshots and the views

```jsonc
view.screenshot {"view": "game", "width": 960, "height": 540}      // the primary camera (edit mode too)
view.screenshot {"view": "scene", "path": "Screenshots/scene.png", "returnData": false}
view.setCamera {"position": [6, 4, 6], "lookAt": [0, 1, 0]}       // the Scene view's editor camera
view.frame {"entities": ["Player"]}                                // fit entities (default: the selection)
view.setOptions {"grid": false, "shading": "unlit"}                // Scene view overlays; {} reads them
view.setGameResolution {"width": 1280, "height": 720}              // or {"aspect": "16:9"}; Screen.width/height
view.pick {"view": "game", "x": 480, "y": 270}                     // the entity under a pixel and its material slot (material.assign's `slot`)
view.getStats {"view": "game"}                                     // draw calls, batches, instances, triangles, LOD groups
lod.setup {"entity": "Tree"}                                       // a LODGroup from children Tree_LOD0, Tree_LOD1, ...
lod.state {}                                                       // the level each LOD group shows from the main camera
lod.recalculateBounds {"entities": ["Tree"]}                       // Size and reference point from the levels' meshes
editor.screenshot {"path": "Screenshots/editor.png"}               // the whole editor window (windowed only)
```

- `view.screenshot` returns a PNG (an image for MCP clients); `path` writes a file (project-relative or
  absolute). Game captures default to the Game view size (`view.setGameResolution`); a scene without an
  active primary camera fails with a hint. Scene captures use the editor camera and, with
  `overlays: true`, the grid, icons, selection outline and the toggles of `view.setOptions` (camera
  frustums and light ranges for the selection). Shading: `lit`, `unlit`, `litWireframe`, `normals`,
  `ambientOcclusion`, `roughness`, `metallic`, `cascades`, `lodLevels` (each LOD level in its colour).
- The views need the scene renderer: a headless editor has it when a GPU exists
  (`editor.info.viewport.available`); otherwise these commands fail with `ViewUnavailable`.
- `editor.screenshot` captures the windowed editor's UI as drawn in the last frame (menus, panels,
  popups): use it to check the UI itself. Headless editors answer `ViewUnavailable`.
- The windowed editor also takes `editor.openWindow {"window": "Inspector"}` (Scene, Game, Hierarchy,
  Inspector, Project, Console, Lighting, ProjectSettings, Build, PolyHaven, Preferences, UndoHistory,
  Shortcuts, Profiler) and `editor.setLayout {"name": "Default"}` (Default, Tall, Wide, 2 by 3); `editor.notify`
  shows a toast there. Everything the person at the editor does is a command too, so `editor.history`
  shows their edits next to yours (each entry's `source` says `ui` or `remote`; the Undo History window
  marks remote ones with a robot icon). The status bar's robot toggle pauses remote control: every
  request except `editor.info` then fails with `Busy` (`data.reason` says why); wait and retry.

Performance: `profiler.capture {"frames": 120}` in Play mode records 120 stepped frames (CPU scopes, GPU
passes, counters); `profiler.getSummary` names the slowest scopes and GPU passes and says whether the CPU or
the GPU bounds the frame, `profiler.getScripts` the slowest scripts per entity. The `profiling` skill has the
whole loop; the windowed editor shows the same in Window > Analysis > Profiler (Ctrl+7).

## 7. Errors and fixes

Errors carry `data.name` and usually `data.hint` (MCP: `isError` with the text). Read the hint first.

| Error | Usual fix |
|-------|-----------|
| `InvalidParams` | `data.errors` lists `{pointer, message}` with "did you mean"; `editor.describe` shows the schema |
| `EntityNotFound` / `AmbiguousReference` | use `data.suggestions` / `data.candidates` ids; `entity.find` |
| `ComponentTypeNotFound`, `FieldNotFound` | `component.list` (names are PascalCase) |
| `AssetNotFound` | `asset.list` / `asset.find`; paths are case-sensitive and start with `Assets/` |
| `PathOutsideAssets` | assets (materials, scenes, prefabs, scripts made with asset.create) live under `Assets/`; other files (README.md, Screenshots/) are written with `asset.write` |
| `ProtectedPath` | `Library/` (caches, session, lock) and the project file are the editor's; settings go through `project.setSettings` |
| `PathOutsideProject` | the path leaves the project (absolute or `..`): use a project-relative path |
| `DebuggerStopped` | the game is stopped in the Lua debugger: inspect with `debug.*`, then `debug.continue` (the `lua-debugging` skill) |
| `ComponentMissing` | `component.add` first (or `ifMissing` / `ifPresent` flags) |
| `WrongPlayMode` | `play.stop` (edit-only: saving, settings, prefab apply, asset/material/script file edits) or `play.start` (input) |
| `UnsavedChanges` | `scene.save`, or pass `"unsavedChanges": "save"` / `"discard"` |
| `NoProject` | `project.open` / `project.create` |
| `LuaError` | `data.line` and the message; fix the script, `lua.check` again |
| `Locked` | another editor has the project: use it (the CLI connects automatically) or quit it |

Export: `build.export {"outputDir": "D:/Builds/MyGame"}` (absolute, outside the project; missing,
empty or an earlier export) copies the runtime, resources, assets and plugins and runs the game headless
(`verify`, `verifyFrames`). The runtime must be built from the editor's sources: otherwise
`BuildFailed` names both build identities and the rebuild command (`data.hint`, e.g. `python
Scripts/build.py --config Dist --target Melaphyre-Runtime`; `editor.info.buildIdentity` is the
editor's). Verification passes only when the game proves it ran: `verification.report` (start scene
loaded, `framesRun` = `frames`, no script faults or engine errors) and `verification.log` (the game's
log; Dist games print nothing else). Otherwise `BuildVerificationFailed` lists `data.problems` with the
report and log. `build.run {"wait": true, "args": ["--test", "--headless"]}` runs the last export (only
exported games run) and returns `log` and `output`; detached runs return `logFile`, the game's log
(`<user log directory>/<game>.log`: `%LOCALAPPDATA%\Melaphyre\Logs` on Windows,
`~/.local/state/Melaphyre/Logs` on Linux, `~/Library/Logs/Melaphyre` on macOS). Save the scene before
exporting.

C# plugin commands appear as `plugin.<plugin>.<action>` (`editor.commands`; MCP `editor_call`), with
their own parameter schema and one undo step each.

Undo: `editor.undo {steps}` / `editor.redo` (play mode has its own history, discarded at stop);
`editor.history` lists entries.

## 8. CLI notes

- Parameters: one JSON object, `key=value` pairs (values parsed as JSON when they parse:
  `position=[0,1,0] select=true`; dotted keys nest: `values.Intensity=3`), `@params.json`, or `-`
  (stdin). Windows PowerShell 5 strips double quotes from arguments: use `key=value`, `@file` or stdin.
- `--json` prints the raw result (or `{"error": ...}`) as one line; `--no-start` never starts an
  editor; `--timeout S`.
- Exit codes: 0 ok, 1 the editor reported an error (or a batch step failed), 2 usage error, 3 no
  editor reachable, 4 timeout, 5 authentication failed, 6 protocol error.
- Offline (no editor): `melaphyre commands [family]`, `melaphyre describe <command>`.
- Logs: `melaphyre log --level warn --since N`.

## 9. Changing the command layer

Commands live in `Melaphyre-Editor/src/Commands/Builtin/<Family>Commands.cpp` (a `CommandBuilder`
with summary, description, JSON schemas, flags and errors, plus a handler that records undo with
`context.Touch(...)` / `TouchFile(...)` before mutating). Every command needs tests through the
registry (`Melaphyre-Tests/src/Editor/`), including undo/redo and error codes; after any change
regenerate the reference with `Melaphyre-Editor --dump-commands-md Docs/EditorCommands.md` (a test
fails when it is stale). Design: `Docs/Design/RemoteControl.md`.
