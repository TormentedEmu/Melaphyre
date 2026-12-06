# Particle systems design

Design of Melaphyre's particle effects: the `ParticleSystem` component (Unity's main module, emission,
shape, the over-lifetime modules, noise, texture sheet animation and the renderer settings in one
reflected component), the reusable `Curve` and `Gradient` types, the CPU simulation, the `Particles`
scene system, instanced drawing in the `SceneRenderer`'s transparent stage, the edit-mode preview, the
`particles.*` commands, scripting and the tests. Contract: Architecture §4.6 (components), §4.8
(renderer), §4.19 (particles).

Contents: 1 Scope · 2 Data model · 3 Curves and gradients · 4 Simulation · 5 Runtime · 6 Rendering ·
7 Edit mode and the editor · 8 Scripting · 9 Errors and limits · 10 Performance · 11 Test plan ·
12 Rejected alternatives

---

## 1. Scope

Goals (what an independent review asked for, "a CPU emitter with billboards, colour and size over
lifetime, and bursts", grown into what most games need from Unity's Shuriken):

- One `ParticleSystem` component, registered through reflection, so serialization, copies, prefabs,
  the Inspector, remote control, Lua and C# come from the registry like every other component.
- Main settings: duration, looping, prewarm, start delay; start lifetime, speed, size, rotation and
  colour, each constant or random between two values; gravity modifier, simulation space (local or
  world), simulation speed, scaled or unscaled time, max particles, a random seed, play on awake and a
  stop action.
- Emission by rate over time, rate over distance and bursts (time, count, cycles, interval,
  probability). Shapes: point, sphere, hemisphere, cone, box and circle, from the volume or the
  surface, with an arc and direction randomization.
- Over-lifetime modules: colour (a gradient), size (a curve), velocity (linear, in local or world
  space, plus drag), rotation; noise; texture sheet animation over the engine's Sprite grid sheets.
- Rendering: camera-facing, stretched, horizontal and vertical billboards; a texture; alpha-blended or
  additive; an HDR intensity for bloom; drawn in the transparent stage, depth-tested without depth
  writes, sorted back to front per emitter; one instanced draw per emitter. Every view that renders a
  scene shows particles; runs without graphics simulate without drawing.
- A deterministic simulation (same seed, calls and frame times → same particles) bounded by max
  particles, structure-of-arrays, without per-particle heap allocation or steady-state churn.
- Editor: module sections in the Inspector (generic reflection metadata, usable by any component),
  curve and gradient key lists with previews, an edit-mode preview of the selected systems with Play,
  Pause, Restart and Stop that never touches the scene file or the undo history, a shape gizmo and a
  pickable icon in the Scene view, `particles.*` commands for agents, and "Effects ▸ Particle System".

Non-goals for 1.0 (Roadmap "Known gaps"): GPU simulation, lit or soft particles, mesh particles,
trails and ribbons, collision, sub-emitters, lights, external forces, inherited emitter velocity,
curves for start values and rates (Unity's MinMaxCurve curve modes), 3D start size and rotation,
shape offsets and mesh or edge shapes, a curve editor with tangents, gradients with separate alpha
keys or fixed mode, a particle material type, and multi-threaded updates.

## 2. Data model

### 2.1 The component

`ParticleSystemComponent` (`Particles/ParticleComponents.h`, serialized key `ParticleSystem`, category
Rendering). Field names are the serialized keys; the Inspector groups them by reflection group (§7.1).
Ranges are `glm::vec2` (x = min, y = max): equal values mean a constant, different values a uniform
random value per particle. Colours are sRGB like every engine colour.

| Group | Field | Default | Meaning |
|-------|-------|---------|---------|
| (main) | `Duration` | 5 | seconds of one cycle (0.05–100000) |
| | `Looping` | true | restart the cycle at its end |
| | `Prewarm` | false | looping systems start as if one cycle had run |
| | `StartDelay` | (0, 0) | seconds before emission starts after Play (a range) |
| | `StartLifetime` | (5, 5) | seconds a particle lives |
| | `StartSpeed` | (5, 5) | units per second along the shape's direction (negative: inwards) |
| | `StartSize` | (1, 1) | world units (the billboard's width) |
| | `StartRotation` | (0, 0) | degrees about the view axis |
| | `StartColor` | white | tint at birth |
| | `RandomStartColor` | false | pick a random mix of `StartColor` and `StartColor2` per particle |
| | `StartColor2` | white | the second colour of `RandomStartColor` |
| | `GravityModifier` | 0 | multiplies the scene's gravity |
| | `SimulationSpace` | Local | `Local`: particles move with the entity; `World`: they stay where they were emitted |
| | `SimulationSpeed` | 1 | multiplies the time step (0–100) |
| | `UpdateMode` | Normal | `UnscaledTime` keeps simulating at time scale 0 (like the Animator) |
| | `PlayOnAwake` | true | start when the scene starts or the entity appears |
| | `MaxParticles` | 1000 | live particles at most (1–1000000); emission beyond it is dropped |
| | `Seed` | 0 | random seed; 0 derives one from the entity's ID |
| | `StopAction` | None | `Disable` or `Destroy` the entity once stopped and empty (play mode only) |
| | `ParticleCount` | 0 | live particles (runtime only, read-only) |
| Emission | `RateOverTime` | 10 | particles per second |
| | `RateOverDistance` | 0 | particles per unit the entity moves |
| | `Bursts` | [] | `{ Time, Count, Cycles, Interval, Probability }` records (§4.3) |
| Shape | `Shape` | Cone | `Point`, `Sphere`, `Hemisphere`, `Cone`, `Box`, `Circle` |
| | `ShapeEmitFrom` | Volume | `Volume` or `Surface` (the sphere's skin, the box's faces, the rim of a cone's base or circle) |
| | `ShapeRadius` | 1 | sphere, hemisphere, cone base and circle radius |
| | `ShapeAngle` | 25 | cone half angle in degrees (0–90) |
| | `ShapeArc` | 360 | degrees around the axis that emit (round shapes) |
| | `ShapeBoxSize` | (1, 1, 1) | box size |
| | `ShapeRandomizeDirection` | 0 | 0: the shape's direction; 1: a random direction |
| Velocity over Lifetime | `VelocityOverLifetimeEnabled` | false | module toggle |
| | `VelocityOverLifetimeLinear` | (0, 0, 0) | units per second added to every particle's motion |
| | `VelocityOverLifetimeSpace` | Local | the space of `Linear` |
| | `VelocityOverLifetimeDrag` | 0 | velocity loses this fraction per second (exponential, 1/s) |
| Color over Lifetime | `ColorOverLifetimeEnabled` | false | module toggle |
| | `ColorOverLifetime` | white → transparent white | gradient multiplied with the start colour |
| Size over Lifetime | `SizeOverLifetimeEnabled` | false | module toggle |
| | `SizeOverLifetime` | 1 → 0 | curve multiplied with the start size |
| Rotation over Lifetime | `RotationOverLifetimeEnabled` | false | module toggle |
| | `RotationOverLifetime` | (45, 45) | degrees per second (a range) |
| Noise | `NoiseEnabled` | false | module toggle |
| | `NoiseStrength` | 1 | units per second of turbulent motion |
| | `NoiseFrequency` | 0.5 | features per unit |
| | `NoiseScrollSpeed` | 0 | how fast the noise field changes (per second) |
| Texture Sheet Animation | `TextureSheetEnabled` | false | module toggle |
| | `TextureSheetStartFrame` | 0 | first frame (a sprite of the texture's grid) |
| | `TextureSheetFrameCount` | 0 | frames used; 0 = every frame from the start frame |
| | `TextureSheetTimeMode` | Lifetime | `Lifetime` (cycles over a particle's life) or `FPS` |
| | `TextureSheetCycles` | 1 | plays per lifetime |
| | `TextureSheetFPS` | 30 | frames per second (`FPS` mode) |
| | `TextureSheetRandomStartFrame` | false | each particle starts at a random frame |
| Renderer | `RenderMode` | Billboard | `Billboard`, `StretchedBillboard`, `HorizontalBillboard`, `VerticalBillboard` |
| | `Texture` | `Builtin/ParticleTexture` | the image (none: plain squares) |
| | `BlendMode` | Alpha | `Alpha` (straight alpha) or `Additive` |
| | `Intensity` | 1 | HDR multiplier of the colour (bloom) |
| | `SortMode` | ByDistance | `ByDistance` (back to front), `OldestInFront`, `YoungestInFront` |
| | `LengthScale` | 2 | stretched billboards: length = size × LengthScale + speed × SpeedScale |
| | `SpeedScale` | 0 | |

Why flat fields with module prefixes rather than nested module structs: reflection fields are flat;
flat fields keep every value addressable as one name in YAML, JSON (`component.setField`), Lua
(`ps.rateOverTime = 20`) and C# (`Set("RateOverTime", 20)`), with ranges, undo and multi-selection for
free. Nested maps would come back to Lua as copies (`ps.emission.rate = 5` would silently do nothing).
The Inspector still shows modules through reflection groups (§7.1).

Why ranges as `vec2`: one value per setting (a script writes `Vec2(1, 3)` or `Vec2(2, 2)`), no mode
field to forget, and the constant case is the degenerate range. Colours need two values, so they have
an explicit `RandomStartColor` switch: a script that sets only `startColor` must not get a mix with a
stale second colour.

Why the shape's axis is local +Y: a new particle system then emits upwards without rotating its entity
(Unity emits along +Z and rotates new systems by -90° about X, a common surprise). The circle lies in
the XZ plane; the hemisphere is the upper half.

### 2.2 Built-in texture

`Builtin/ParticleTexture` (handle 43): a generated 64 × 64 white image whose alpha falls off smoothly
from the centre (a soft disc), the default `Texture`. Clearing the field draws plain squares (pixel
effects, confetti).

## 3. Curves and gradients

`Math/Curve.h` and `Math/Gradient.h` are reusable value types:

- `Curve`: keys `{ Time, Value }`, times in [0, 1] (clamped), sorted on assignment (stable), at most
  `Curve::MaxKeys` = 32. `Evaluate(t)` interpolates linearly and holds the end values outside the keys;
  an empty curve evaluates to 1 (no effect as a multiplier).
- `Gradient`: keys `{ Time, Color }` (RGBA, sRGB), the same rules, at most 32 keys; an empty gradient is
  opaque white. Keys blend linearly in sRGB space, which is also how the particle colour multiplies
  (§4.5).

Reflection knows them (`FieldTraits<Curve>`, `FieldTraits<Gradient>`): a field of either type is an
`Array` of `Map` records with element metadata (`FieldInfo::ElementFields`: `Time` and `Value`, or
`Time` and `Color`) and a presentation (`FieldPresentation::Curve` / `Gradient`), so any component can
declare one with `builder.Field(name, &T::Member)`. Files and JSON hold the records
(`SizeOverLifetime: [{Time: 0.0, Value: 1.0}, {Time: 1.0, Value: 0.0}]`), Lua sees tables
(`{ { Time = 0, Value = 1 }, ... }`), C# JSON objects. Readers accept a colour as a `Color`, a `Vec4` or
four numbers, refuse non-finite numbers, and clamp times.

Why records rather than `Vec2` keys: one shape for curves, gradients and bursts, self-describing files,
and room for tangents later without a format change.

## 4. Simulation (`Particles/ParticleSimulation`)

`ParticleSimulation` is the emitter and its particles, independent of scenes: it receives the
component's settings, the emitter's world matrix, the world gravity and a time step. Unit tests drive
it directly.

### 4.1 Storage

Structure of arrays sized to a capacity (positions and velocities as `vec3` arrays; age, lifetime,
start size, size, rotation, angular velocity, a per-particle random value as `float` arrays; start
colour as `vec4`; the current colour packed as RGBA8). The capacity grows geometrically (at least 64,
doubling, capped at `MaxParticles`) and never shrinks while the simulation lives, so a steady effect
allocates nothing per frame. Dead particles are removed by stable compaction inside the update loop:
emission order is kept, which is also the `YoungestInFront` draw order.

### 4.2 Playback state

`Play` (from stopped: time 0, a start delay drawn from `StartDelay`, bursts reset, the noise field at its
start, prewarm pending; from paused: resume), `Pause` (nothing moves), `Stop(clear)` (emission ends; live
particles finish their lives unless cleared), `Clear`, `Emit(count)` (now, from the shape, whatever the
state; returns how many were added), `Restart` (stop, clear, reseed, play) and `Simulate(seconds)` (below).
A non-looping system stops emitting at the end of its duration and stays playing until its last particle
dies. `IsPlaying`, `IsPaused`, `IsEmitting`, `IsAlive` (playing or particles left) mirror Unity. The
transition to stopped-and-empty (which also ends a pause) is reported once by the next `Update`, also when
it happened inside `Simulate`, so the stop action (§5.2) always runs.

`Simulate(seconds)` fast-forwards with the emitter where it is, after a pending prewarm. Its work is
bounded, not its steps: only the end matters, so when every live particle dies before the last two
longest lifetimes (`2 × StartLifetime.y`), the time before them is passed over without particles (the
cycle time, start delay, bursts and rate move on; nothing is drawn), and the rest runs in equal steps of
1/30 s, fewer when steps × `MaxParticles` would exceed 10 million particle updates (at most 3000 steps,
`ParticleSimulation::SimulateSteps`). One lifetime is what can still be alive at the end; the one before
lets a full system settle into its steady turnover. Systems with hundreds of thousands of particles
therefore fast-forward in coarser steps (semi-implicit Euler: their paths are less exact), and the
largest take about 0.4 s in a Release build (§10).

Prewarm (looping systems, from stopped): before the first update (or `Simulate`), one `Duration` is
simulated that way with the emitter where it is; the start delay is skipped, as in Unity.

### 4.3 Emission

Each update advances the cycle time by the step (after the start delay) and emits:

- **Rate over time**: an accumulator with exact birth times inside the step (`(j - a) / rate`), so
  emission does not clump at low frame rates and counts do not depend on how time is split.
- **Rate over distance**: the world distance the entity moved this update times the rate, births spread
  along the path (world simulation space) or at the shape (local space).
- **Bursts**: `Count` particles at `Time` seconds into the cycle, then every `Interval` seconds for
  `Cycles` times in total (0 = until the cycle ends), each firing with `Probability`. Burst state resets
  when the cycle loops.
- Loops: a step that crosses the end of the duration emits up to the end, wraps and continues (after
  1000 wraps in one step, for very short durations, the rest of the step passes without births).

A particle born `preAge` seconds before the end of the step starts that far along its motion (velocity,
gravity) and life, at the emitter position interpolated along the step (world space), so a moving
emitter leaves a continuous stream. Births are tried oldest first; once the system holds `MaxParticles`
the rest of the step's births are dropped.

A step's work is bounded whatever the settings. Births more than the longest start lifetime
(`StartLifetime.y`) before the end of the step would be dead at its end: they are passed over without
drawing anything (the cycle time, the rate's fraction and the bursts' firings move on arithmetically), so
zero lifetimes with endless bursts cost nothing, and long steps fill the system with the births that
live. The births that may live are tried at most 2 × `MaxParticles` + 1024 times per step, burst firings
included (a firing that fails its probability, or a birth whose drawn lifetime is already over, uses one
attempt); once the system is full or the attempts are used up, the rest of the step passes without births.

### 4.4 Shapes

Positions and directions are built in the shape's frame (axis +Y) from four uniform random numbers:

| Shape | Volume | Surface | Direction |
|-------|--------|---------|-----------|
| Point | the origin | the origin | +Y |
| Sphere | uniform in the ball (radius × ∛u) | on the sphere | outwards |
| Hemisphere | upper half ball | upper half sphere | outwards |
| Cone | uniform on the base disc | on the base's rim | tilted from +Y by `ShapeAngle` × (distance from the centre / radius); a zero radius spreads directions uniformly over the cone's cap |
| Box | uniform in the box | on the faces (area-weighted) | +Y |
| Circle | uniform on the disc (XZ plane) | on the rim | outwards in the plane |

`ShapeArc` limits the azimuth of round shapes to [0, arc). `ShapeRandomizeDirection` blends the
direction towards a random unit vector. In world space the emitter's world matrix places the shape
(translation, rotation and scale); in local space particles stay in the entity's frame and render
through its world matrix.

### 4.5 Update

Per live particle, in one loop: age, removal, gravity (`GravityModifier` × gravity, converted into
local space with the inverse of the world matrix's 3 × 3 part), drag (`v *= e^(-drag·dt)`), position
(`(v + linear + noise) · dt`), rotation, then size and colour from 256-entry tables baked from the curve
and the gradient each update (cheap, and always current after edits). Colour = start colour × gradient
in sRGB space (sRGB is close to a power law, so this matches multiplying linear values closely), packed
to RGBA8 once per particle per update, shared by every view. Noise is 3D value noise sampled at the
particle position × frequency, scrolled along Y by `NoiseScrollSpeed`, one sample per axis. The lattice
repeats every 1024 cells along Y, so the scroll offset wraps there without a seam and keeps its precision
however long a system runs; `Play` from stopped starts it over, so a restart replays the same noise. Sizes
stay within [0, 100000] whatever the size curve holds.

The update also computes the simulation-space bounds (positions ± the largest size, plus the stretch
length for stretched billboards) used for culling and sorting.

### 4.6 Determinism

Each simulation owns a PCG32 stream (`Math/Random.h`) seeded from `Seed` (0: a hash of the entity's
UUID) when the simulation is created, on `Restart` and when `Seed` changes; Play, Stop, Emit and loops
continue it. Every particle draws the same 13 numbers in the same order whatever modules are on, so
toggling a module never reshuffles the others. Births passed over (dead before the end of their step,
beyond the step's attempts, or in time `Simulate` skips) draw nothing: what is skipped depends only on
the settings and the steps, so runs still repeat. No wall clock, no threads: the same seed, calls and
step sequence produce bit-identical particles. Systems instantiated at run time get random UUIDs; give them
a `Seed` when a run must repeat exactly.

## 5. Runtime (`Melaphyre/Particles`)

### 5.1 Module

`Particles` depends on Core, Math, Reflection, Scene and Asset (asset handles only); the renderer depends on
it (it reads the simulations), scripting does not (the methods are reflection methods). The simulation state lives on
the entity as `ParticleSystemState` (an EnTT component holding the `ParticleSimulation`, deliberately
not registered with reflection: never serialized, copied, undone or shown), so the renderer finds the
particles of play mode and of the edit-mode preview the same way, and destroying an entity frees them.

| File | Role |
|------|------|
| `ParticleComponents.h` | the component, its enums and `ParticleBurst` |
| `ParticleComponentRegistration.cpp` | reflection and the methods (§8) |
| `ParticleSimulation` | §4, and `ParticleSystemState` |
| `ParticleMath` | shape sampling and value noise (pure functions) |
| `ParticleSceneSystem` | the `ISceneSystem` "Particles" (§5.2) |
| `ParticlePreview` | the edit-mode preview (§7.2) |

### 5.2 Scene system

`ParticleSceneSystem` ("Particles", `Order` 300, also in Simulate mode: effects are visual and need no
scripts) creates a state for every `ParticleSystem` at start and when one is added, plays those with
`PlayOnAwake` that are active in the hierarchy, and drops states when components or entities go.
Deactivating an entity stops and clears its systems; reactivating replays those with `PlayOnAwake`
(Unity's behaviour). It simulates in `OnPostUpdate`, after the last transform update of the frame, so
the emitter's final position for the frame is used (scripts may move it in `OnLateUpdate`). The step is
the scene's scaled frame time (unscaled with `UpdateMode: UnscaledTime`) × `SimulationSpeed`, clamped to
0.25 s. A paused scene does not call its systems, so particles freeze. After each update the component's
`ParticleCount` is written; when a system becomes stopped and empty, its `StopAction` disables
(`Scene::SetEntityActive`) or destroys (deferred) the entity.

Gravity comes from a provider the engine installs (`ParticleSceneSystem::SetGravityProvider`): the
running physics scene's gravity (so `Physics.gravity` applies), else the project's physics setting,
else (0, -9.81, 0). The module stays free of Physics and Project.

## 6. Rendering (`Renderer/ParticleRenderer`)

- **Extraction**: `RenderScene` collects active particle systems in hierarchy order (`ParticleItem`:
  entity, world matrix, order). Per view, `ParticleRenderer::Prepare` culls each emitter by its world
  bounds, resolves its texture (missing: white, reported once by the resource cache) and frames, and
  writes one 48-byte instance per particle (`ShaderInterop/Particles.h`: world position, size, world
  velocity, rotation, RGBA8 sRGB colour, the frame's UV rectangle as four 16-bit values) into one
  structured buffer per renderer, uploaded once per frame like the sprites'.
- **Order**: alpha-blended systems with `ByDistance` are sorted back to front per view (a stable radix
  sort on the view depth); `OldestInFront` reverses emission order; additive systems are not sorted (the
  sum does not depend on order). Emitters are interleaved with the transparent meshes by the view depth
  of their bounds' centre, so a fire behind a window draws before the window.
- **Draw**: one instanced draw per emitter (`draw(6, count)`, first instance in push constants) with the
  `Particles` shader: the vertex shader builds the quad (camera-facing in the camera's plane; stretched
  along the screen-projected velocity with the head at the particle; horizontal in the XZ plane;
  vertical facing the camera about +Y), the pixel shader multiplies the texture, the linear colour and
  `Intensity`. Pipelines: depth test without depth writes, no culling, straight alpha (`AlphaBlend`) or
  `Additive` (the shader premultiplies), into the HDR target before post-processing, so bloom and
  tonemapping apply.
- **Texture sheets**: frames are the texture's sprites in grid order (`Sprite0..N-1`, Design/UI.md §4.2;
  a `Single` sprite is one frame, a texture without sprites is one frame of its whole image), looked up
  in the asset registry and cached per texture and asset generation. Frame = start + ⌊progress × count⌋
  wrapped, with progress = age / lifetime × cycles or age × FPS / count, plus a random start offset.
- **Stats**: `SceneRendererStats::Particles` (systems drawn, particles drawn, draws, culled systems).
- Views: the editor's Scene and Game views, play mode, the runtime and screenshots all render through
  `SceneRenderer`, so all show particles; without graphics nothing is extracted.
- Editor overlays: a procedural particle icon (`EditorIcon::Particles`) makes systems pickable; the
  selected systems' shapes are drawn as wire gizmos (lines).

## 7. Edit mode and the editor

### 7.1 Inspector metadata (generic)

Reflection gains presentation metadata that any component can use:

- `FieldInfo::Group`: consecutive fields with the same group form a collapsible section in the
  Inspector; a `Bool` field marked `GroupToggle()` is drawn as the section's checkbox.
- `FieldInfo::Presentation`: `RandomRange` (a `Vec2` drawn as one value or min/max, switched by a
  Constant/Random menu), `Curve` (a plot plus the key list), `Gradient` (a colour bar over a checkerboard
  plus the key list).
- `FieldInfo::ElementFields`: the keys of `Map` elements of an array (name, type, range, tooltip), drawn
  as rows per element with add and remove; the Lua annotations turn them into table types
  (`{ Time: number, Count: integer, ... }[]`).

The ParticleSystem card is the generic drawer plus a preview bar (§7.2): Play/Pause, Restart, Stop, the
playback time and the particle count; in play mode the same controls act on the running system.

### 7.2 Preview

`ParticlePreview` (owned by the `EditorContext`) simulates selected particle systems (and particle
systems below them) in the edit scene, plus those started with `particles.play`/`particles.restart`,
with the editor's frame time. It adds and removes `ParticleSystemState` only, so the scene file, the
dirty flag and the undo history never change; deselected systems (not started by a command) lose their
particles, and play mode, scene changes and project changes end the preview. The preview reads the
component every frame, so edits show at once; a changed `Seed` restarts the stream.

### 7.3 Commands

| Command | Does |
|---------|------|
| `particles.play {entities?}` | edit mode: starts or resumes the preview; play mode: `Play()` |
| `particles.pause {entities?}` | pauses |
| `particles.stop {entities?, clear?}` | stops emitting (and clears) |
| `particles.restart {entities?, time?, paused?}` | stop, clear, reseed, play, then simulate `time` seconds in fixed steps (deterministic: the same call gives the same particles), optionally paused there |
| `particles.state {entities?}` | read-only: mode, playing, paused, emitting, alive, time, particle count, capacity, bounds per system |

`entities` defaults to the selection; entities without a ParticleSystem fail with `ComponentMissing`.
None of them records undo (they change no scene data). `entity.create` gains the `ParticleSystem`
preset and the Hierarchy's create menu "Effects ▸ Particle System" uses it (one undo step).

## 8. Scripting

Fields come from reflection (`ps.rateOverTime`, `ps.startColor`, `ps.bursts`, read-only
`ps.particleCount`). Methods (`MethodInfo`s, so Lua, C# `ComponentProxy.Invoke` and remote control share
them): `Play()`, `Pause()`, `Stop(Clear?)`, `Restart()`, `Emit(Count)`, `Clear()`, `Simulate(Seconds)`,
`IsPlaying()`, `IsPaused()`, `IsEmitting()`, `IsAlive()`. They fail (a Lua error) when the scene is not
playing or the entity has no ParticleSystem; `Emit` refuses negative counts and more than
`MaxParticles`. C#: the typed `ParticleSystem` wrapper in `Melaphyre.ScriptCore` (like `Animator`).

## 9. Errors and limits

- Fields are clamped to their ranges by reflection; the simulation sanitizes the settings again each
  update (non-finite values from direct C++ writes become defaults, inverted ranges are swapped), so no
  NaN reaches the GPU. Curve values may be any finite number (`Curve::Evaluate` stays finite between
  its keys); particle sizes are clamped to [0, 100000], and the renderer drops non-finite instance sizes.
  Curves and gradients with more than 32 keys, bursts lists over 64 entries and malformed records are
  refused with errors that name the field and element.
- Limits: 1,000,000 particles per system, 100,000 particles per burst, burst intervals of at least
  0.01 s, steps clamped to 0.25 s, 2 × `MaxParticles` + 1024 birth attempts per step (§4.3), 1000 loop
  wraps per step, `Simulate` at most 3000 steps and about 10 million particle updates (§4.2). A
  non-finite world matrix skips the update (warned once per entity).
- Memory: 72 bytes per particle of capacity on the CPU (eleven arrays), 48 bytes per drawn particle per
  view on the GPU (the instance buffer).

## 10. Performance

The update is one pass over the arrays (no virtual calls, no allocation), the rendering one pass per
view plus the sort. The opt-in benchmarks (`Melaphyre-Tests --no-skip --test-case="Particles benchmark*"`,
and with `--test-suite=GPU` for the renderer) run one emitter of 100,000 live particles in world space with
gravity, drag, colour and size over lifetime (50,000 born and 50,000 dying per second). Release build,
Windows 11, MSVC, one thread, RTX 3090 Ti; the best of three runs after bounding the step and `Simulate`
work (the first measurements, with the shared machine's CPU saturated by other work, in brackets):

| Work | Time |
|------|------|
| `Update` of 100,000 particles | 2.5 ms per frame (3.8–5.6 ms) |
| the same with noise | 9.0 ms per frame (16–22 ms) |
| `Emit(100000)` in one call | 12 ms (22–32 ms) |
| `Simulate(100)` of the same system (100 steps of the last 4 s) | 0.20 s |
| `Simulate(100)` with `MaxParticles` 1,000,000 at 500,000 a second (10 steps) | 0.41 s |
| `SceneRenderer::Render` CPU time with 100,000 sorted alpha particles (extraction, radix sort, 4.8 MB of instances, submission) | 5.9 ms per frame (18–26 ms) |

A 60 Hz game can afford about 100,000 simulated and drawn particles on one core; noise costs three
value-noise lookups per particle and is the module to use sparingly. Spreading emitters over threads, cheaper
noise and GPU sorting are the next steps when budgets grow (Roadmap "Known gaps").

## 11. Test plan

- Unit (`Melaphyre-Tests/src/Particles`): curves and gradients (evaluation, clamping, sorting, limits,
  Value round trips, malformed records), the random stream, emission counts per rate (independent of the
  step split), rate over distance, bursts (cycles, intervals, probability, loops), start delay,
  prewarm, lifetimes, max particles, shapes inside their volumes and on their surfaces with the right
  directions, arcs, simulation spaces (local particles follow the entity, world ones stay), gravity,
  drag, linear velocity, colour and size over lifetime, determinism (same seed → identical arrays,
  different seed → different, restarts with scrolling noise), Play/Pause/Stop/Clear/Restart/Simulate
  states, sanitizing (sizes from extreme curves); bounded work (zero lifetimes with the most and endless
  bursts, the step's attempts, long `Simulate` calls filling the system like short ones, the step plan);
  the scene system (play on awake, activation, stop actions, also after `Simulate`, unscaled time,
  component edits, destroyed entities) and the preview (no scene changes, deselection).
- Reflection and serialization: the component in the registry and defaults tests, `BuildFullScene`.
- GPU (`TEST_SUITE("GPU")`): alpha blending and additive blending give the expected pixels, an opaque
  mesh in front hides particles (depth test) while particles never hide what is behind them in depth
  (no depth writes), back-to-front sorting, stretched billboards, texture sheet frames.
- Editor: `particles.*` through the registry (edit and play mode, errors, no history entries), the
  `ParticleSystem` preset with undo/redo, the Inspector's groups, curves and gradients in the UI harness.
- Lua: `Particles/ParticleSystem.test.lua` covers every field and method; the FeatureTest's `Particles`
  suite uses every member (`--api-coverage`).
- Sample: `Projects/EffectsDemo` self-test in the "Sample games" suite.

## 12. Rejected alternatives

- **GPU simulation (compute)**: scales further, but needs readbacks for `particleCount`, bounds and
  stop actions, makes determinism depend on the device, and cannot run headless without a GPU. CPU
  structure-of-arrays handles hundreds of thousands of particles per frame, which covers the target
  games; GPU simulation can be added behind the same component later.
- **One instance buffer per emitter**: more buffers and binding sets; one buffer per renderer per frame
  with a first-instance offset is what sprites and text already do.
- **Separate module components (Emission, Shape, ...)**: Unity's modules are not components either;
  splitting would scatter one effect over many cards and break prefab-level "one effect = one
  component".
- **Simulation state inside the scene system**: the edit-mode preview has no running systems, and the
  renderer would need a provider interface to reach either; a non-reflected EnTT component reaches both
  and dies with its entity.
- **Sorting all transparent particles of every emitter together**: correct for interpenetrating
  effects but a merge of every particle per frame; per-emitter sorting plus emitter order is Unity's
  model and enough for effects that do not intersect.
