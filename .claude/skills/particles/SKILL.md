---
name: particles
description: Make and change particle effects in Melaphyre - the ParticleSystem component (emission, bursts, shapes, colour/size/velocity/rotation over lifetime, noise, texture sheets, render modes, blending), its edit-mode preview and particles.* commands, scripting it from Lua or C#, and testing effects deterministically - and work on the Particles module, the ParticleRenderer or their tests. Use whenever a game needs fire, smoke, sparks, explosions, trails or magic, or when anything under Melaphyre/src/Melaphyre/Particles, Renderer/ParticleRenderer or shaders/Particles changes.
---

# Particles

Design: `Docs/Design/Particles.md`. Contract: `Docs/Architecture.md` §4.20. Example: `Projects/EffectsDemo`
(fire with a flipbook, smoke, sparks, an explosion on Space, a magic trail, self-test).

## The model in six lines

- One `ParticleSystem` component per effect; child entities hold more systems (an explosion and its smoke).
- Ranges are `Vec2` (min, max): equal ends are a constant (`StartLifetime: [1, 2]`, `StartSize: [0.5, 0.5]`).
  Colours are sRGB; `RandomStartColor` mixes `StartColor` and `StartColor2`.
- The shape's axis is the entity's **+Y**: a new system emits upwards. Cone, sphere, hemisphere, box, circle,
  point; `ShapeEmitFrom: Surface` for shells and rims; `ShapeArc` for part of a round shape.
- Modules have a toggle (`ColorOverLifetimeEnabled`, `SizeOverLifetimeEnabled`, `VelocityOverLifetimeEnabled`
  (linear velocity and drag), `RotationOverLifetimeEnabled`, `NoiseEnabled`, `TextureSheetEnabled`). Curves and
  gradients are key lists: `[{Time: 0, Value: 1}, {Time: 1, Value: 0}]`, `[{Time: 0, Color: [1,1,1,1]}, ...]`.
- `SimulationSpace: World` for trails and smoke that must stay where they were emitted; `Local` moves the whole
  effect with its entity. `RateOverDistance` emits as the entity moves (trails).
- Rendering: `Billboard`, `StretchedBillboard` (sparks: `LengthScale`, `SpeedScale`), `HorizontalBillboard`,
  `VerticalBillboard`; `BlendMode: Additive` for fire and glow (with `Intensity` > 1 bloom picks it up),
  `Alpha` for smoke (sorted back to front). `Texture` empty draws squares; a texture imported with
  `SpriteMode: Grid` is a flipbook for `TextureSheetEnabled`.

## Build an effect with commands

```jsonc
entity.create {"name": "Fire", "preset": "ParticleSystem", "position": [0, 0, 0], "components": {"ParticleSystem": {
  "RateOverTime": 60, "StartLifetime": [0.6, 1.0], "StartSpeed": [1.2, 2.2], "StartSize": [0.7, 1.1],
  "Shape": "Cone", "ShapeAngle": 12, "ShapeRadius": 0.35, "BlendMode": "Additive", "Intensity": 2,
  "ColorOverLifetimeEnabled": true, "ColorOverLifetime": [{"Time": 0, "Color": [1, 0.8, 0.4, 0]}, {"Time": 0.15, "Color": [1, 0.7, 0.3, 1]}, {"Time": 1, "Color": [0.6, 0.1, 0, 0]}],
  "SizeOverLifetimeEnabled": true, "SizeOverLifetime": [{"Time": 0, "Value": 0.6}, {"Time": 1, "Value": 0.3}]}}}
asset.setImportSettings {"asset": "Assets/Textures/FireSheet.png", "settings": {"SpriteMode": "Grid", "GridCellWidth": 64, "GridCellHeight": 64}}
component.set {"entities": ["Fire"], "component": "ParticleSystem", "values": {"Texture": "Assets/Textures/FireSheet.png", "TextureSheetEnabled": true, "TextureSheetTimeMode": "FPS", "TextureSheetFPS": 20}}
particles.restart {"entities": ["Fire"], "time": 1.5, "paused": true}   // edit mode: a deterministic moment
view.screenshot {"view": "game", "path": "Screenshots/fire.png", "returnData": false}
particles.state {"entities": ["Fire"]}                                    // count, time, playing, world bounds
particles.stop {"entities": ["Fire"], "clear": true}                      // ends an unselected preview
```

- Selecting a system in the editor previews it (and systems below it) in the Scene and Game views without
  touching the scene, its file or the undo history; `particles.play/pause/stop/restart` do the same for any
  system. In play mode the same commands drive the running systems.
- One-shot effects: `Looping: false`, `PlayOnAwake: false`, a burst at `Time: 0`, and `StopAction: Destroy` when
  the effect is spawned from a prefab (it removes itself when its last particle dies).
- Budget: `MaxParticles` bounds each system (memory grows with use, up to it).

## Script it

```lua
local fire = Scene.FindEntityByName("Fire"):GetComponent("ParticleSystem")
fire:Play()          -- from the beginning when stopped, resumes when paused
fire:Pause()
fire:Stop(true)      -- true clears the live particles; without it they finish their lives
fire:Restart()       -- stop, clear, reseed and play: the same seed replays the same effect
fire:Emit(30)        -- now, from the shape; returns how many were added
fire:Simulate(0.5)   -- fast-forward (bounded work: only the last two lifetimes are simulated)
local alive = fire:IsAlive() and fire.particleCount > 0
fire.rateOverTime = 120                     -- every field, camelCase
fire.sizeOverLifetime = { { Time = 0, Value = 1 }, { Time = 1, Value = 0 } }
```

The methods need a playing scene. C#: `ParticleSystem.Of(entity)?.Emit(30)` (`Melaphyre.ScriptCore`).

## Test effects deterministically

- A run repeats for the same `Seed`, calls and frame times; `Seed: 0` derives a seed from the entity's ID
  (different per runtime-spawned instance). Set seeds on effects a test checks.
- Self-tests read `particleCount`, `IsPlaying()`, `IsAlive()`; bursts give exact counts
  (`Bursts: [{Time: 0, Count: 80}]` → 80 after the first update), rates over seconds are exact up to one
  particle. Particles update in `OnPostUpdate`: a coroutine sees the count of the previous frame.
- Unit tests: `Melaphyre-Tests/src/Particles` (simulation and scene system), `Renderer/GpuParticleTests.cpp`
  (pixels), `Editor/ParticleCommandTests.cpp`, `Editor/ParticleInspectorTests.cpp`,
  `Lua/Particles/ParticleSystem.test.lua`, FeatureTest `Suites/Particles.lua`, the EffectsDemo self-test.
  Use step sizes that are binary fractions (1/64 s) where counts must be exact.

## Engine work

- Map: `Particles/ParticleComponents.h` (fields), `ParticleComponentRegistration.cpp` (reflection, methods),
  `ParticleSimulation` (structure of arrays, emission, update), `ParticleMath` (shapes, noise),
  `ParticleSceneSystem` (play mode, stop actions, gravity provider), `ParticlePreview` (edit mode),
  `Renderer/ParticleRenderer` + `shaders/Particles/Particles.hlsl` + `ShaderInterop/Particles.h` (instances,
  sorting, sheets), `Melaphyre-Editor/src/Commands/Builtin/ParticleCommands.cpp`, `Viewport/ParticleGizmos`.
- A new field: add it to the component, register it (group, display name, range, tooltip), sanitize it in
  `ParticleSimulation::Sanitize`, cover it in `Suites/Particles.lua` and `ParticleSystem.test.lua` (read and
  write: `--api-coverage`), regenerate the Lua API files and add it to `BuildFullScene`.
- Never allocate per particle or per frame in the update: arrays grow geometrically to `MaxParticles` only.
  Every particle draws the same 13 random numbers in the same order (§4.6 of the design) so toggling a module
  never reshuffles the others.
- Benchmark (Release): `Melaphyre-Tests --no-skip --test-case="Particles benchmark*"` and with
  `--test-suite=GPU` for the renderer.
