# Melaphyre architecture

Melaphyre is a production-grade 3D game engine for Windows, macOS and Linux (Ubuntu 24.04+)
with a Unity-style editor. This document is the contract every module is built against.
When code and this document disagree, fix one of them in the same change.

Source requirements: [`GameEngineDoc.md`](../GameEngineDoc.md). Working rules: [`AGENTS.md`](../AGENTS.md).
Progress: [`Roadmap.md`](Roadmap.md).

---

## 1. Goals

- **Simple and straightforward to use**, like Unity: entities with components, a hierarchy,
  an inspector, prefabs, Play/Pause/Step, one-click export of a standalone game.
- **Solid as a rock**: deterministic builds from vendored sources, warnings as errors,
  assertions, exhaustive unit tests, Vulkan validation clean, no crashes on bad input
  (malformed files, script errors, missing assets are reported, never fatal).
- **Fully controllable by AI agents**: every editor operation is a named command with a JSON
  schema, reachable over a local JSON-RPC socket, a CLI, an MCP server and a headless batch
  mode. Text-based, diff-friendly asset formats. Screenshots on demand.
- **Cross-platform from day one**: no OS calls outside `Platform/`; Vulkan everywhere
  (MoltenVK on macOS).

Non-goals for 1.0 (documented extension points, not implemented): terrain, D3D12 backend, console
platforms, multi-viewport (floating OS windows) editor, and networking beyond server-authoritative
replication (client-side prediction, lag compensation, encryption, matchmaking; §4.19).

## 2. Repository layout

```
Melaphyre/                            repository root (git); `origin` = GitHub (public), `local` = Remote/Melaphyre.git (bare backup, ignored)
├─ GameEngineDoc.md                   the user's requirements
├─ AGENTS.md, CLAUDE.md               agent/developer guidelines
├─ README.md, LICENSE                 overview; the engine's licence (MIT)
├─ THIRD-PARTY-NOTICES.md             licences of the vendored libraries, fonts and HDRIs
├─ CMakeLists.txt, CMakePresets.json  build entry points
├─ cmake/                             CMake helper modules (warnings, shaders, dotnet, resources)
├─ Scripts/                           build.py, test.py, format.py (cross-platform helpers)
├─ .github/workflows/                 CI: linux.yml, windows.yml, macos.yml (every push/PR)
├─ Docs/                              GettingStarted.md, Architecture.md, Roadmap.md, CI.md, ScriptingAPI.md,
│                                     EditorCommands.md, Design/
├─ Melaphyre/                         core engine — static library `Melaphyre`
│  ├─ src/Melaphyre.h                 client umbrella header
│  ├─ src/mppch.h / mppch.cpp         precompiled header
│  ├─ src/Melaphyre/<Module>/...      engine modules (namespace Melaphyre)
│  ├─ src/Platform/<Backend>/...      platform/back-end implementations (Vulkan, GLFW, Windows, Posix, ...)
│  ├─ shaders/                        HLSL sources, compiled to SPIR-V at build time and embedded
│  ├─ Resources/                      engine runtime resources (fonts, built-in HDRIs) — shipped with games
│  └─ vendor/                         third-party code (see vendor/README.md)
├─ Melaphyre-Editor/                  editor — static lib `Melaphyre-EditorLib` + executable `Melaphyre-Editor`
│  ├─ src/                            EditorApp.cpp (entry), EditorLayer, Panels/, Commands/, Remote/, Export/
│  └─ Resources/                      editor-only resources (icon font, layouts)
├─ Melaphyre-Runtime/                 game player executable (no editor code) — what exported games run
├─ Melaphyre-Cli/                     `melaphyre` command-line client: JSON-RPC calls, MCP stdio server
├─ Melaphyre-ScriptCore/              C# managed API assembly for plugins (Melaphyre.ScriptCore.dll)
├─ Melaphyre-Tests/                   doctest unit/integration tests + test assets
├─ Projects/FeatureTest/              the all-features test project (every component, the whole scripting API)
└─ Templates/                         new-project templates (Empty, 3D Starter, Plugin)
```

Build output goes to `build/<preset>/bin/<Config>/` (never into the source tree). Each
executable directory contains a `Resources/` copy (engine + editor resources) so binaries
run from anywhere.

## 3. Build system

- CMake ≥ 3.28, C++20, generators: Ninja Multi-Config (preferred) or Visual Studio.
- Configurations: `Debug` (asserts, validation layers, no optimization), `Release`
  (optimized, asserts and logging on), `Dist` (optimized, `MP_DIST` defined: asserts compiled
  out, logs to file only). The profiler is in every configuration, off until switched on ([Design/Profiler.md](Design/Profiler.md)). Exported games use the `Dist` runtime when built.
- Presets: `windows-msvc`, `linux-gcc`, `linux-clang`, `macos-clang` (+ `-ci` variants).
- `Scripts/build.py` wraps configure+build and sets up the MSVC environment on Windows;
  `MP_BUILD_ROOT` moves the build directories out of the checkout (`$MP_BUILD_ROOT/<preset>`);
  `Scripts/test.py` builds and runs every test suite; `Scripts/format.py` checks/fixes style.
- Engine code compiles with `/W4 /permissive- /WX` (MSVC) and `-Wall -Wextra -Wpedantic -Werror`
  (GCC/Clang, without `-Wmissing-field-initializers`). Vendored code is compiled with warnings off and included as `SYSTEM`.
- Sources are collected with `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)` per module so
  parallel work never conflicts on source lists.
- Options: `MP_BUILD_EDITOR` (ON), `MP_BUILD_TESTS` (ON), `MP_ENABLE_DOTNET` (AUTO: ON when a
  .NET 10+ SDK and its host pack are found), `MP_WARNINGS_AS_ERRORS` (ON),
  `MP_ENABLE_ASAN` (OFF: AddressSanitizer for every target, vendored code included; MSVC
  `/fsanitize=address` without `/RTC` and incremental linking, the ASan runtime DLLs copied next to the
  executables; GCC/Clang `-fsanitize=address -fno-omit-frame-pointer`; `cmake/MelaphyreSanitizers.cmake`).
  `Scripts/build.py --asan` and `Scripts/test.py --asan` use a separate `build/<preset>-asan` directory.
- Prerequisites: a C++20 compiler, CMake, Python 3.10+, the Vulkan SDK (for `dxc`, validation
  layers and MoltenVK on macOS). Optional: .NET SDK 10+ for C# plugins.
- No Vulkan library is linked: the loader is opened at run time (`Platform/Vulkan/VulkanLoader`),
  so every executable starts on machines without Vulkan. `Vulkan-Headers` carries
  `VK_NO_PROTOTYPES` and `VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1` for NVRHI and the engine alike.
- Build identity: every build runs `cmake/GenerateBuildInfo.cmake` (target `Melaphyre-BuildInfo`,
  `cmake/MelaphyreBuildInfo.cmake`), which writes `generated/<Config>/Melaphyre/Core/BuildIdentity.h`
  only when the identity changed (an unchanged identity rebuilds nothing; a changed one recompiles
  `Core/BuildInfo.cpp` and relinks). Identity = `<version>+<sources, 12 digits>`, plus
  `.dirty.<12 digits of a SHA-256>` of the uncommitted changes (tracked diff and untracked files with
  their contents) under the folders the editor and runtime are built from (`CMakeLists.txt`,
  `CMakePresets.json`, `cmake/`, `Melaphyre/`, `Melaphyre-Editor/`, `Melaphyre-Runtime/`,
  `Melaphyre-ScriptCore/`; docs, projects, tests and scripts do not count). `<sources>` is a SHA-256 of
  those folders' git tree hashes, so a commit that leaves them alone keeps the identity (the header's
  commit is then the one it was first written for, and nothing is rebuilt). The configuration is not
  part of it: a Debug editor and a Dist runtime from the same sources match. Without git (not found
  at configure time, or not a git checkout) the identity is `<version>+unknown`: such builds match
  each other by version only, and the exporter warns. `GetBuildInfo()` (`Core/BuildInfo.h`) exposes
  it; every executable logs it at start (`Melaphyre <identity> (<Config>)`), `editor.info` returns it
  and `Melaphyre-Runtime --version` prints it as one JSON line.
- Shaders: `cmake/MelaphyreShaders.cmake` finds the Vulkan SDK's `dxc` (configuration fails with
  instructions when it is missing; `-DMP_DXC_EXECUTABLE=` overrides) and compiles every manifest
  entry at build time (`MP_SHADER_DEBUG_INFO=ON`: `-Od -Zi` for RenderDoc). C++20 module scanning
  is off (`CMAKE_CXX_SCAN_FOR_MODULES`): no modules are used and the scan slows every build.

## 4. Module map

```
Core ─┬─ Events, Math, Debug (profiling)
      ├─ Reflection ── Scene ──┬─ Asset ──┬─ UI ── Renderer ── ImGui
      │                        │          ├─ Particles ──┘ (the renderer draws the simulations)
      │                        │          ├─ Audio (its mixer settings type, AudioMixerSettings, is part of Project:
      │                        │          │         Project includes Audio/AudioMixerSettings.h, plain data only)
      │                        │          ├─ Physics ─┬─ Animation (root motion moves characters)
      │                        │          │            └─ Navigation (bakes static colliders; Recast/Detour)
      │                        │          └─ Networking (+ Project settings; ENet only in Platform/ENet)
      │                        ├─ Input (actions over Core's InputState; its settings types are part of Project,
      │                        │         and it reads the active Project's name and settings: one pair of modules)
      │                        └─ Project
      └─ Platform (GLFW window/input, Vulkan device, OS services, ENet transport)
Scripting (Lua)  → Scene, Asset, UI, Physics, Audio, Animation, Networking, Navigation, Renderer (queries, quality settings), Input
Plugins (C#)     → Scene, Networking, Input, Physics (joint breaks), Audio (mixer), Navigation, Scripting bridge, editor command registry (through an interface)
Editor           → everything; Runtime → everything except Editor
```

A lower module never includes a higher one. Cross-module calls go through interfaces
declared in the lower module (for example `ISceneSystem`).

`Engine::Initialize` (`Melaphyre/Engine/Engine.cpp`) is the single wiring point. It registers
components and importers (including those of asset types owned by other modules, such as the
Audio module's `AudioClipImporter`), starts graphics, audio and physics, connects the consumers of
assets to the asset manager (`AssetAudioClipProvider` for audio clips,
`LoadMeshColliderFromAssets` for mesh colliders, `AssetScriptProvider` for Lua scripts and
prefabs, and a listener that drops cached colliders and hot-reloads scripts when assets change,
attached to every newly activated asset manager), and opens the project's assets last. While a scene
plays, the `ScriptSystem` subscribes a `ScriptPhysicsBridge` to the scene's physics, so collisions
and triggers reach `OnCollision*`/`OnTrigger*` from each side's point of view.

### 4.1 Core (`Melaphyre/Core`)

Hazel's structure, adapted:

- `Base.h`: `Ref<T>`/`Scope<T>` (+ `CreateRef`, `CreateScope`), `BIT(x)`, `MP_BIND_EVENT_FN`,
  `MP_EXPAND_MACRO`, `MP_STRINGIFY_MACRO`, platform/config macros.
- `PlatformDetection.h`: `MP_PLATFORM_WINDOWS|LINUX|MACOS`, compiler, architecture.
- `Assert.h`: `MP_CORE_ASSERT(cond, ...)`, `MP_ASSERT(...)` (debug break + log, compiled out in
  Dist), `MP_CORE_VERIFY(cond, ...)` (always evaluated, asserts only outside Dist).
- `Log.h`: spdlog-backed `MP_CORE_TRACE/INFO/WARN/ERROR/CRITICAL` (engine) and
  `MP_TRACE/...` (client). Sinks: colored console (not in Dist), rotating file in the user log
  directory, and an in-memory ring buffer (`LogBuffer`) the editor console and the RPC `log.*`
  commands read. The file is `<user log directory>/<executable name>.log` — Windows
  `%LOCALAPPDATA%\Melaphyre\Logs`, Linux `$XDG_STATE_HOME/Melaphyre/Logs` (default
  `~/.local/state/Melaphyre/Logs`), macOS `~/Library/Logs/Melaphyre` — with the previous runs kept as
  `<name>.1.log`, `<name>.2.log`, ...; `--log-file <path>` (every application, applied by
  `ApplicationMain` before anything logs) writes this exact file instead, emptied first, and a path
  that cannot be opened is a command-line error. `--help` and `--version` runs log nowhere. `fmt::formatter` specializations for glm vectors/quaternions/matrices and `UUID`.
- `Application`: `ApplicationSpecification { Name, WorkingDirectory, CommandLineArgs,
  Headless, WindowWidth/Height, WindowResizable, WindowFullscreen, FrameLimit, FixedFrameTime }`,
  `LayerStack`, main loop, `SubmitToMainThread`, `Close()`, `DetachAllLayers()`. `Headless = true`
  runs without a window or swapchain (tests, batch, servers); `FixedFrameTime` gives every frame the
  same timestep (deterministic test runs). `FrameLimiter` caps a loop's frame rate.
- Frame hooks without a Core → Renderer dependency: `GraphicsContext` (`BeginFrame`, `EndFrame`,
  `OnFramebufferResize`, `WaitIdle`, `IsLost`; implemented by `GraphicsDevice`) and
  `UIFrameHost` (`BeginUIFrame`, `EndUIFrame`; implemented by `ImGuiLayer`). The application
  holds both as non-owning pointers (`SetGraphicsContext`, `SetUIFrameHost`): the engine owns the
  device, the ImGui layer registers itself. Each frame: `BeginFrame` → every layer's `OnUpdate` →
  `BeginUIFrame` → every layer's `OnImGuiRender` → `EndUIFrame` → `EndFrame` (present). Nothing
  runs while minimized; a lost device ends the loop with exit code 1; the GPU is idle before
  layers detach.
- `Platform::DisableErrorDialogs()` (called by `ApplicationMain` and the test main): unless a
  debugger is attached, C runtime assertion reports (the `assert()` of vendored ImGui and NVRHI)
  go to stderr instead of a modal dialog, so automated runs end instead of hanging.
- `EntryPoint.h`: `main` → `CreateApplication(ApplicationCommandLineArgs)` (defined by the app).
- `Window` (abstract) → `Platform/GLFW/GLFWWindow` (`GLFW_NO_API`, Vulkan surface creation,
  DPI scale, cursor modes, fullscreen toggle).
- `Layer`, `LayerStack`, `Timestep`, `Timer`, `UUID` (random 64-bit; 0 = invalid),
  `Buffer`/`ScopedBuffer`, `Hash` (FNV-1a 64 for strings).
- `Input`: static query API over an `InputState` updated from events once per frame:
  `IsKeyDown/Pressed(ThisFrame)/Released(ThisFrame)`, mouse buttons, position, delta,
  scroll, gamepads (GLFW). Supports **injection** (`Input::InjectKey`, `InjectMouseButton`,
  `InjectMousePosition`) so tests and AI agents can drive games deterministically. Key and
  mouse codes mirror GLFW values (`KeyCodes.h`, `MouseCodes.h`). Named actions with rebinding are
  built on it in the Input module (§4.22).
- `FileSystem`: read/write text and binary, **atomic writes** (temp file + rename), directory
  helpers, `GetExecutableDirectory()`, `GetUserDataDirectory()` (per-OS), `GetResourcesDirectory()`.
- `Platform/<OS>` services (behind `Melaphyre/Core/Platform.h`): high-resolution time,
  process spawning with captured output (`Process::Run`), localhost TCP sockets
  (`TcpListener`/`TcpStream`), environment variables, opening URLs/folders.
- **Profiler** (`Melaphyre/Debug`, design: [`Design/Profiler.md`](Design/Profiler.md)): in every
  configuration, off until `Profiler::SetEnabled(true)` (an `MP_PROFILE_*` site costs one relaxed atomic load while off: its scope id is registered on first use while recording, without a static guard).
  `MP_PROFILE_FUNCTION()`, `MP_PROFILE_SCOPE(name)` and `MP_PROFILE_SCOPE_CATEGORY(name, category)` record
  scopes (named once per site, the category from the source file's module) into a lock-free ring per
  thread; `Application::Run` makes each iteration a frame (`BeginFrame`/`EndFrame`; frames nest, so a
  frame the editor runs inside another is recorded on its own), and the main thread collects every
  thread's scopes into `ProfileFrame`s: a history ring (300 frames) and explicit captures of N frames.
  Frames carry GPU pass timings (the renderer's `GpuProfiler`, §4.8), counters (`Engine/EngineProfiling`:
  render statistics, entities, physics bodies, script instances, Lua memory, audio voices, GPU memory) and
  the entity names of script samples. `ProfileAnalysis` summarizes frames (slowest scopes by self and total
  time with percentiles, GPU passes, counters, slowest scripts, the CPU-vs-GPU verdict);
  `ProfileCaptureFile` reads and writes captures (`.mprof`: JSON, zstd above 1 MiB) and exports Chrome
  traces. The clock is injectable (`Profiler::SetClock`) for tests.

### 4.2 Events (`Melaphyre/Events`)

Hazel's blocking event system: `Event`, `EventDispatcher`, `EventType`, categories.
Application events (window close/resize/focus/drop files), key events
(pressed with repeat/released/typed), mouse events (moved/scrolled/button pressed/released).

### 4.3 Math (`Melaphyre/Math`)

glm with `GLM_FORCE_DEPTH_ZERO_TO_ONE`, `GLM_FORCE_RADIANS`, `GLM_ENABLE_EXPERIMENTAL`
(set globally by CMake). Right-handed, **+Y up, −Z forward** (glTF and Unity-style
"forward" for cameras is −Z in view space; `Transform.forward` = rotation × (0,0,−1)).
Helpers (`Math/Math.h`, `Math/Geometry.h`, `Math/Projection.h`): `DecomposeTransform`,
`ComposeTransform`, `LookRotation`, Euler helpers (`EulerDegreesToQuat`, `QuatToEulerDegrees`
using glm's convention: q = quat(radians(euler)), i.e. X, then Y, then Z about the fixed axes),
`AABB`, `Plane`, `Ray` (box/plane/sphere/triangle tests), `Frustum` (works with conventional,
reversed and infinite projections).

The renderer uses **reversed-Z** depth (near = 1, far = 0) with an infinite-far perspective
for gameplay cameras; projection helpers live in `Math/Projection.h`. Clip-space Y points up: the
Vulkan back end flips the viewport, so projections never flip Y.

### 4.4 Reflection (`Melaphyre/Reflection`)

One reflection description per component drives **serialization, the inspector, undo,
remote control, Lua and C# access**. Nothing component-specific is hand-written in those
systems unless the generic behavior is insufficient (custom inspector drawers, methods).

- `Value` (`Reflection/Value.h`): a tagged union of `None, Bool, Int (int64), Float (double),
  String, Vec2, Vec3, Vec4, Quat, Color3, Color4, Enum (int64 index; names live in the FieldInfo),
  Entity (UUID), Asset (AssetHandle + AssetType), Array (vector<Value>), Map (ordered
  vector<pair<string, Value>>)`. Conversion to and from YAML and JSON lives in
  `Reflection/ValueSerialization`.
- `FieldInfo`: `Name` (PascalCase, stable: it is the serialized key), `DisplayName`, `Type`,
  `ElementType` (arrays), `AssetFilter`, `EnumNames`, `Min`/`Max`/`Step` (numbers and every component
  of vectors are clamped), `Tooltip`, flags (`Hidden`, `ReadOnly` — not editable from the inspector or
  remote control, `RuntimeOnly` — never serialized or copied) and type-erased getter/setter
  (member-pointer based, or named accessor functions through `ComponentBuilder::Property`). Editor
  metadata (`Design/Particles.md` §7.1): `Group` (consecutive fields form one inspector section),
  `Presentation` (`GroupToggle` — a Bool drawn as its section's checkbox, `RandomRange` — a Vec2 (min,
  max), `Curve`, `Gradient`) and `ElementFields` (the keys of the Map records of an array field, which
  the Lua annotations turn into table types). `Curve` and `Gradient` (`Math/`) are field types:
  arrays of `{ Time, Value }` / `{ Time, Color }` records; `Reflection::RecordReader` reads records in
  setters.
- `ComponentInfo`: `Name` (e.g. `"Light"`; the C++ type is `LightComponent`), `DisplayName`,
  `Category` (menu group in "Add Component"), `Description`, `Fields`, flags (`Hidden`, `Required`,
  `RuntimeOnly`), and type-erased operations on an EnTT registry: `Has`, `Add`, `Remove`, `Get`,
  `GetConst`, `CopyTo`, `Reset`, plus `Methods` (named callables for scripting/RPC, e.g.
  `Rigidbody.AddForce`, added by the module that implements them with
  `ComponentRegistry::AddMethod` when it initializes).
- `ComponentRegistry`: registration at startup (`RegisterCoreComponents()`,
  `RegisterPhysicsComponents()`, ...), lookup by name or `entt::id_type`, iteration in a
  stable display order. Registration is explicit (no static-initialization tricks).
- Field names convert mechanically per consumer: YAML, RPC and C# (component JSON) use the
  PascalCase name; Lua uses camelCase (`Intensity` → `intensity`).
- `FieldInfo::Set` is lenient and safe for untrusted input: numbers convert between Int and Float
  and are clamped to the field's range; non-finite numbers and out-of-range integers are errors;
  enums accept names or indices; vectors accept arrays of finite numbers; Quat values accept Euler
  degrees or `[x, y, z, w]` (the Transform's `Rotation` field is Euler degrees in files and RPC; its
  setter also takes a quaternion Value). Asset text references (paths, `Builtin/...`) are resolved by
  the readers through an `IAssetReferenceResolver`. Errors name the field.
- Serialization (`Reflection/ValueSerialization.h`): YAML numbers use the shortest exact text
  (`0.1`, not `0.100000001`); vectors are flow sequences; strings that would read back as another
  type are quoted. JSON writes entity and asset IDs as strings (JavaScript clients lose 64-bit
  integers). Schema-less maps (script properties) keep their types: references are tagged
  (`!entity 123`, `!asset 456`) and whole floats keep `.0`. Readers reject nesting deeper than 64
  levels and YAML alias expansions beyond a million elements.

### 4.5 Scene (`Melaphyre/Scene`)

EnTT registry wrapped Hazel-style: `Scene`, `Entity` (handle + scene pointer, cheap to copy).

- `Scene::CreateEntity(name, parent = {})`, `CreateEntityWithUUID`, `DestroyEntity`
  (deferred to end of frame while running; immediate in edit mode), `DuplicateEntity`,
  `FindEntityByName`, `FindEntitiesWithTag`, `GetEntityByUUID` (EnTT's flat `dense_map`), `GetPrimaryCamera`.
- Hierarchy: `RelationshipComponent { Parent, Children (ordered) }`; `Entity::SetParent(p,
  keepWorldTransform)`; cycles rejected. `GetHierarchyOrder()` keeps the entity handles in hierarchy
  order with each parent's position, checks them against the live hierarchy on every call (one linear
  pass, no lookups) and rebuilds them when anything moved; the per-frame walks use it
  ([Design/Instancing.md](Design/Instancing.md) §2). World transforms are cached in
  `WorldTransformComponent` (runtime, not serialized) and brought up to date before physics, scripts'
  late update and rendering: an entity whose local transform, parent and parent matrix are unchanged
  keeps its matrix (code that writes a matrix itself calls `WorldTransformComponent::Invalidate`).
- Active state: `EntityInfoComponent::Active` is "activeSelf"; `IsActiveInHierarchy()` also
  checks ancestors. Inactive entities do not render, simulate, play audio or run scripts.
  `Entity::SetActive` / `Scene::SetEntityActive` (and `SetComponentField` on `EntityInfo`) tell the
  running systems at once (`ISceneSystem::OnEntityActiveChanged`, once per entity whose
  active-in-hierarchy state changed, parents first); `SetParent` reports `OnEntityParentChanged` and
  the activation it causes. Direct writes of `Active` are found by the next `UpdateWorldTransforms()`
  (every frame starts with one), which compares each entity against the state it last reported
  (`WorldTransformComponent::ActiveInHierarchy`), so systems never poll the hierarchy.
- `Scene::Copy(const Scene&)` deep-copies every registered component (used by Play mode).
- Field edits through reflection go through `Scene::SetComponentField(entity, component, field,
  value)` (conversion and range rules of `FieldInfo::Set`), which then calls
  `ISceneSystem::OnComponentChanged` on the running systems (Lua writes use it; editor and remote
  control should too). Code writing component structs directly does not notify, so systems that
  must see every field change keep comparing (physics compares collider and rigidbody fields).
- Clocks: `GetTime`/`GetLastDeltaTime` are scaled; `GetUnscaledTime`/`GetLastUnscaledDeltaTime`
  keep running while the time scale is 0 (a stepped frame of a paused scene counts one fixed step).
- Lifecycle: `OnRuntimeStart()`, `OnRuntimeStop()`, `OnUpdateRuntime(Timestep)`,
  `OnUpdateEditor(Timestep)`, `OnSimulationStart/Stop/Update` (physics without scripts, like
  Hazel's simulate mode), `SetPaused`, `Step(frames)`.
- **Scene systems**: `ISceneSystem` with `OnRuntimeStart`, `OnRuntimeStop`, `OnBeginFrame`,
  `OnFixedUpdate`, `OnUpdate`, `OnLateUpdate`, `OnPostUpdate`, `OnPauseChanged`,
  `OnEntityCreated/Destroyed`, `OnComponentAdded/Removed` (copies made by Duplicate/Instantiate
  report `OnEntityCreated` plus each non-required component, parents first). The
  scene owns systems created by a `SceneSystemRegistry` (physics, audio, scripting, plugins),
  so `Scene.cpp` never changes when a subsystem is added.
- Serialization (`SceneSerializer`): YAML, fully reflection-driven, stable key order,
  entities written in hierarchy order. Unknown components/fields produce warnings, never
  failures. Versioned (`FileVersion: 2`, which ends with an `EntityCount` so a file cut short is an
  error; version 1 files have none and still load) with an upgrade hook.
- Prefabs (`Prefab` asset): a serialized entity subtree. `Scene::Instantiate(prefab,
  position, rotation, parent)` creates new UUIDs and **remaps every Entity-typed field inside
  the subtree** to the new copies. Instances carry `PrefabInstanceComponent { Prefab,
  SourceEntity, Overrides }`: they follow their prefab (an apply, a changed file, a scene loaded later)
  except for the values that are their own, which scene files record
  ([`Design/Prefabs.md`](Design/Prefabs.md), `Scene/PrefabInstance.h`).

#### Update order (runtime, per frame — Unity-compatible)

1. Input state update (events, injected input), `Time` update (time scale, pause, step).
2. Pending "Start" calls for scripts created last frame.
3. Fixed loop (accumulator, `FixedTimestep` default 1/60 s, max 8 steps per frame): scripts
   `OnFixedUpdate` → physics step → contact/trigger callbacks. Transforms of interpolated bodies show
   their simulated pose meanwhile; after the loop, one interpolated for rendering (if enabled per body).
4. Scripts `OnUpdate`, then coroutines resume; then Animators (state machines, poses, root motion).
5. Scripts `OnLateUpdate`.
6. Transform propagation.
7. Audio listener/source updates.
8. Deferred destruction and deferred scene loads.
9. Rendering (outside the scene: the layer calls the `SceneRenderer`).

### 4.6 Components

Every component is a plain struct in `Melaphyre/Scene/Components.h` (or the module's own
`*Components.h`) with defaults, registered in the reflection registry. `Hidden` components do
not appear in "Add Component". Field names below are the serialized names.

| Component | Fields (defaults) | Notes |
|-----------|-------------------|-------|
| `IDComponent` | `ID: UUID` | Hidden, always present |
| `EntityInfoComponent` | `Name: "Entity"`, `Tag: "Untagged"`, `Layer: 0` (0–31), `Active: true` | Hidden (drawn as the inspector header), always present |
| `RelationshipComponent` | `Parent: UUID(0)`, `Children: [UUID]` | Hidden, always present |
| `TransformComponent` | `Translation: vec3(0)`, `Rotation: quat(identity)` (serialized as Euler degrees), `Scale: vec3(1)` | Local space; always present. Keeps an Euler hint so files and the inspector show the angles that were entered; `SetRotation`/`SetRotationEuler` keep both in sync |
| `CameraComponent` | `Primary: true`, `Projection: Perspective\|Orthographic`, `FieldOfView: 60` (vertical degrees), `OrthographicSize: 5` (half height), `NearClip: 0.1`, `FarClip: 1000`, `ClearMode: Skybox\|SolidColor`, `BackgroundColor: (0.19,0.30,0.47,1)`, `Depth: 0` | Highest-priority active primary camera renders the Game view |
| `LightComponent` | `Type: Directional\|Point\|Spot`, `Color: (1,1,1)`, `Intensity: 1` (directional: lux-like multiplier; point/spot: candela-like), `Range: 10`, `InnerConeAngle: 25`, `OuterConeAngle: 35` (degrees), `CastShadows: true`, `ShadowSoftness: 1` (light size for PCSS), `ShadowBias: 0.002`, `ShadowNormalBias: 0.02` | Directional lights face their forward (−Z) |
| `MeshRendererComponent` | `Mesh: Asset<StaticMesh>`, `Materials: [Asset<Material>]` (one per submesh; empty slot = default material), `CastShadows: true`, `ReceiveShadows: true` | Unity's MeshFilter + MeshRenderer in one |
| `SkinnedMeshRendererComponent` | `Mesh: Asset<StaticMesh>` (with joint weights), `Skeleton: Asset<Skeleton>`, `Materials: [Asset<Material>]`, `Bones: [Entity]` (one per skeleton joint), `CastShadows: true`, `ReceiveShadows: true` | GPU-skinned in every pass; its own transform cancels out (glTF); `Docs/Design/Animation.md` |
| `AnimatorComponent` | `Controller: Asset<AnimatorController>`, `Speed: 1` (0–100), `RootMotion: Off\|Apply\|Manual`, `UpdateMode: Normal\|UnscaledTime` | State machine over the entity's bones; methods `Play`, `CrossFade`, `Set/Get{Float,Integer,Bool}`, `SetTrigger`, `GetBone`, `Attach`, ... (§4.17) |
| `SkyLightComponent` | `Environment: Asset<EnvironmentMap>` (an HDR texture), `Intensity: 1`, `Rotation: 0` (degrees about Y), `ShowSkybox: true`, `SkyboxBlur: 0` (0–1) | First active one lights the scene (IBL + skybox) |
| `FogComponent` | `Color: (0.62,0.7,0.78)`, `Intensity: 1`, `Density: 0.02` (per metre), `Height: 0` (world Y), `HeightFalloff: 0.1`, `StartDistance: 0`, `MaxOpacity: 1`, `SkyOpacity: 1` | First active one covers the scene (SceneRenderer.md §14.4) |
| `PostProcessComponent` | `Exposure: 0` (EV compensation), `AutoExposure: false`, `Tonemapper: ACES\|AgX\|PBRNeutral\|Reinhard\|None`, `BloomEnabled: true`, `BloomIntensity: 0.04`, `BloomThreshold: 1`, `SSAOEnabled: true`, `SSAORadius: 0.5`, `SSAOIntensity: 1`, `FXAAEnabled: true`, `Gamma: 2.2` | First active one applies to every camera |
| `ParticleSystemComponent` | `Duration: 5`, `Looping: true`, `Prewarm`, `StartDelay`/`StartLifetime: (5,5)`/`StartSpeed: (5,5)`/`StartSize: (1,1)`/`StartRotation` (vec2 ranges: random between x and y), `StartColor`, `RandomStartColor`, `StartColor2`, `GravityModifier`, `SimulationSpace: Local\|World`, `SimulationSpeed`, `UpdateMode`, `PlayOnAwake: true`, `MaxParticles: 1000`, `Seed: 0` (from the entity's ID), `StopAction: None\|Disable\|Destroy`, `ParticleCount` (runtime, read-only); emission (`RateOverTime: 10`, `RateOverDistance`, `Bursts`), shape (`Shape: Cone`, emit from volume or surface, radius, angle, arc, box size, randomize direction), modules (velocity with drag, colour gradient, size curve, rotation, noise, texture sheet), renderer (`RenderMode`, `Texture: Builtin/ParticleTexture`, `BlendMode: Alpha\|Additive`, `Intensity`, `SortMode`, stretch scales) | CPU simulation per entity (§4.20, `Design/Particles.md`); methods `Play`, `Pause`, `Stop(Clear)`, `Restart`, `Clear`, `Emit(Count)`, `Simulate(Seconds)`, `IsPlaying`, `IsPaused`, `IsEmitting`, `IsAlive` |
| `LODGroupComponent` | `Levels: [{ ScreenRelativeHeight: 0.5, Renderers: [Entity] }]` (the most detailed first, at most 8), `LocalReferencePoint: (0,0,0)`, `Size: 1` (local units), `ForceLOD: -1` | Each view shows the first level whose threshold the group's height on screen (× `Graphics.lodBias`) reaches, none below the last (culled); a level may list nested groups (culled while it is hidden); a renderer two unrelated groups list draws only while both show it; models' `<name>_LOD<n>` nodes make one; methods `GetCurrentLOD`, `RecalculateBounds` (Design/Instancing.md §5) |
| `SpriteRendererComponent` | `Sprite: Asset<Sprite>`, `Color: (1,1,1,1)`, `FlipX/FlipY: false` (mirror about the pivot), `DrawMode: Simple\|Sliced`, `Size: (1,1)` (world units, Sliced), `SortingLayer: 0`, `OrderInLayer: 0` | Unlit 2D image in the local XY plane facing +Z; drawn after transparent meshes by layer, order, then back to front, batched by texture (Design/UI.md §4) |
| `RigidbodyComponent` | `Mass: 1`, `LinearDamping: 0.05`, `AngularDamping: 0.05`, `UseGravity: true`, `IsKinematic: false`, `Interpolate: true`, `ContinuousCollision: false`, `FreezePosition: bvec3`, `FreezeRotation: bvec3` | Unity semantics: a collider without a rigidbody is static |
| `BoxColliderComponent` | `Size: (1,1,1)`, `Center: (0,0,0)`, `IsTrigger: false`, `Friction: 0.6`, `Restitution: 0` | Scaled by the transform's world scale |
| `SphereColliderComponent` | `Radius: 0.5`, `Center`, `IsTrigger`, `Friction`, `Restitution` | |
| `CapsuleColliderComponent` | `Radius: 0.5`, `Height: 2` (total, Y axis), `Center`, `IsTrigger`, `Friction`, `Restitution` | |
| `MeshColliderComponent` | `Mesh: Asset<StaticMesh>` (empty = MeshRenderer's mesh), `Convex: false`, `IsTrigger`, `Friction`, `Restitution` | Non-convex only on static/kinematic bodies |
| `CharacterControllerComponent` | `Height: 2`, `Radius: 0.5`, `StepHeight: 0.3`, `SlopeLimit: 45`, `Center`, `RideMovingGround: true` | Jolt `CharacterVirtual`; `Move(delta)`, `isGrounded`; carried along by what it stands on |
| `FixedJointComponent`, `HingeJointComponent`, `SliderJointComponent`, `DistanceJointComponent`, `PointJointComponent`, `SwingTwistJointComponent` | `ConnectedBody: Entity` (none = the world), `Anchor`, `AutoConfigureConnectedAnchor`, `ConnectedAnchor`, `BreakForce`, `BreakTorque` (0 = unbreakable), `EnableCollision`; hinge `Axis`, limits, motor, spring, friction; slider `Axis`, limits, motor; distance `MinDistance`/`MaxDistance` (-1 = start distance), spring; swing twist cone and twist limits | Jolt constraints (§4.9); `IsConnected`, `GetForce`, `GetTorque`, `GetAngle`, `GetPosition`, `GetDistance`; `OnJointBreak` |
| `NavMeshSurfaceComponent` | `NavMeshData: Asset<NavMesh>`, `UseGeometry: PhysicsColliders\|RenderMeshes`, `CollectChildrenOnly`, `IncludeLayers: -1`, `AgentRadius: 0.5`, `AgentHeight: 2`, `MaxSlope: 45`, `StepHeight: 0.4`, `VoxelSize: 0` (= radius / 3), `MinRegionArea: 2` | Baked by `navigation.bake` (§4.23) |
| `NavMeshAgentComponent` | `Speed: 3.5`, `Acceleration: 8`, `AngularSpeed: 120`, `StoppingDistance: 0`, `Radius: 0.5`, `Height: 2`, `BaseOffset: 0`, `ObstacleAvoidance: true`, `AvoidanceQuality: 2`, `UpdatePosition: true`, `UpdateRotation: true`; runtime only: `IsStopped`, `HasPath`, `RemainingDistance`, `Velocity`, `Destination` | `SetDestination`, `Stop`, `Warp` (§4.23) |
| `AudioSourceComponent` | `Clip: Asset<AudioClip>`, `Volume: 1` (0–1), `Pitch: 1` (0.01–3; no reverse playback), `Loop: false`, `PlayOnAwake: true`, `Spatial: true`, `MinDistance: 1`, `MaxDistance: 50`, `Rolloff: Logarithmic\|Linear`, `DopplerLevel: 1` (0–5; 0 disables doppler), `OutputBus: ""` (a mixer bus; empty = Master) | Methods: `Play`, `Pause`, `UnPause`, `Stop`, `IsPlaying`, `PlayOneShot(Clip, VolumeScale)`, `GetTime`, `SetTime(Seconds)` |
| `AudioListenerComponent` | `Volume: 1` (0–10, scales the scene) | First active one is the listener (else the primary camera) |
| `ScriptComponent` | `Scripts: [{ Script: Asset<LuaScript>, Enabled: true, Properties: Map }]` | Several Lua behaviours per entity, like MonoBehaviours |
| `TextRendererComponent` | `Text: ""`, `Font: Asset<Font>` (empty = Inter), `FontSize: 32` (pixels in Screen space, canvas units in UI text, world units ×100 in World space), `Color: (1,1,1,1)`, `Space: Screen\|World`, `Anchor: TopLeft…BottomRight\|Center` (9 values: the screen point and the same point of the text block, so also the block's pivot), `Offset: vec2` (screen pixels added after anchoring, +x right, +y down for every anchor), `Alignment: Left\|Center\|Right` (lines inside the block; UI text: inside the rect), `VerticalAlignment: Top\|Middle\|Bottom`, `Wrap: true` (UI text only) | Screen-space text, 3D text (ScriptingAPI.md "Screen text"), or with a `RectTransform` UI text laid out in its rect by its canvas (never by the screen-text pass) |
| `CanvasComponent` | `SortOrder: 0`, `ScaleMode: ConstantPixelSize\|ScaleWithScreenSize`, `ReferenceResolution: (1920,1080)`, `ScreenMatchMode: MatchWidthOrHeight\|Expand\|Shrink`, `MatchWidthOrHeight: 0.5`, `ScaleFactor: 1`, `FirstSelected: Entity` | Root of a screen-space UI (§4.18); nested canvases are plain elements |
| `RectTransformComponent` | `AnchorMin/AnchorMax: (0.5,0.5)`, `Pivot: (0.5,0.5)`, `AnchoredPosition: (0,0)`, `SizeDelta: (100,100)`, `Rotation: 0` (degrees, clockwise), `Scale: (1,1)` | Unity's RectTransform with y down: (0,0) is the parent's top-left; replaces the Transform of UI elements |
| `ImageComponent` | `Sprite: Asset<Sprite>`, `Texture: Asset<Texture2D>`, `Color`, `Type: Simple\|Sliced\|Filled`, `PreserveAspect`, `FillCenter`, `FillMethod: Horizontal\|Vertical\|Radial360`, `FillOrigin: Left\|Right\|Top\|Bottom`, `FillAmount: 1`, `FillClockwise`, `RaycastTarget: true` | Without a sprite or texture a solid rectangle |
| `RectMaskComponent` | `Padding: vec4` (left, top, right, bottom) | Clips its subtree (drawing and pointer) to its rect |
| `ButtonComponent`, `ToggleComponent`, `SliderComponent` | shared: `Interactable: true`, `TargetGraphic: Entity`, `Normal/Highlighted/Pressed/Selected/DisabledColor`, `FadeDuration: 0.1`, `Navigation: Automatic\|Horizontal\|Vertical\|Explicit\|None`, `SelectOnUp/Down/Left/Right: Entity`; Toggle: `IsOn: true`, `Graphic: Entity`; Slider: `Value: 0`, `MinValue: 0`, `MaxValue: 1`, `WholeNumbers`, `Direction: LeftToRight\|RightToLeft\|BottomToTop\|TopToBottom`, `FillRect`, `HandleRect` | Selectables of the event system (§4.18); a slider drives its fill's and handle's anchors |
| `ScrollRectComponent` | `Content: Entity` (a child of the viewport), `Viewport: Entity` (empty = self), `Horizontal: true`, `Vertical: true`, `Inertia: true`, `DecelerationRate: 0.135`, `ScrollSensitivity: 1` | Drag and wheel scrolling, clamped |
| `HorizontalLayoutGroupComponent`, `VerticalLayoutGroupComponent` | `Padding: vec4`, `Spacing: 0`, `ChildAlignment` (9 values), `ControlChildWidth/Height`, `ChildForceExpandWidth/Height`, `ReverseArrangement` | Unity's algorithm (min, preferred, flexible) |
| `GridLayoutGroupComponent` | `Padding`, `CellSize: (100,100)`, `Spacing`, `StartCorner`, `StartAxis`, `ChildAlignment`, `Constraint: Flexible\|FixedColumnCount\|FixedRowCount`, `ConstraintCount: 2` | |
| `LayoutElementComponent` | `IgnoreLayout`, `MinSize/PreferredSize/FlexibleSize: (-1,-1)` (negative = unset) | Sizes a layout group gives the element |
| `NetworkIdentityComponent` | `NetworkId: 0`, `Owner: 0` (read-only: set while a session runs), `DestroyWithOwner: true`, `ReplicateActive: true` | Makes an entity networked: spawned (`Network.Spawn`) or, placed in the scene, bound when a server starts; methods `IsOwner`, `SendToServer`, `SendToClients`, `SendToOwner`, `SetOwner` (§4.19) |
| `NetworkTransformComponent` | `SyncPosition: true`, `SyncRotation: true`, `SyncScale: false`, `Interpolate: true` | Replicates the local transform from the server; clients interpolate `InterpolationDelay` behind (§4.19) |
| `PrefabInstanceComponent` | `Prefab: Asset<Prefab>`, `SourceEntity: UUID`, `Overrides: string[]` | Hidden; links instances to their prefab, and what they have of their own |
| `WorldTransformComponent` | `Matrix: mat4` | Hidden, runtime only |

Adding a component is covered by the `add-component` skill: struct, registration,
inspector (only if the generic drawer is not enough), scripting exposure, tests, and an
entity using it in `Projects/FeatureTest`.

### 4.7 Assets (`Melaphyre/Asset`)

Implementation-ready design: [`Design/Assets.md`](Design/Assets.md). Recipe: the `assets` skill.

- **Identity** (`AssetTypes.h`, `Asset.h`, usable by Reflection and Scene without the rest of the
  module): `AssetHandle` = `UUID`; 0 = none, `1..1023` built-in, `>= 1024` project assets and
  sub-assets, bit 63 = memory asset (never serialized). `AssetType`: `Scene, Prefab, Model,
  StaticMesh, Material, Texture2D, EnvironmentMap, AudioClip, LuaScript, Font, PluginAssembly,
  Skeleton, AnimationClip, AnimatorController, Sprite`.
  `Asset` is the base class (`GetHandle()`, `GetAssetType()`, `MP_ASSET_TYPE(Type)`); `Prefab`
  (in Scene) derives from it. Assets are CPU data only, immutable once handed out (a re-import
  replaces the object; materials and memory assets may be edited and then bumped with
  `MarkAssetModified`).
- Every importable file under a project's `Assets/` has a sidecar **`.meta`** (YAML: `FileVersion`,
  `Handle`, `Type`, `Importer { Name, Version }`, `Settings`, `SubAssets`), exactly like Unity, so
  references survive renames. Models (glTF/GLB) expose **sub-assets** with stable keys (`Mesh<i>`,
  `Material<i>`, `Texture<t>`, `Texture<t>@sRGB|@Linear` for a texture used both ways, `Skeleton<i>`,
  `Animation<i>`) whose handles are stored in the model's `.meta` and re-matched by name, then key,
  on re-import.
- **Managers** (`AssetManager.h`): `AssetManagerBase` (implements `IAssetReferenceResolver`):
  `GetAsset<T>(handle)` imports lazily and caches; `GetAssetType`, `GetAssetState` (`Unloaded,
  Loaded, Missing, Failed`), `GetMetadata`, `GetAssetVersion` (bumps on every reload; the renderer
  compares it), `ResolveReference`/`GetReferenceText`, `AddMemoryAsset`/`RemoveMemoryAsset`, and
  events (`AssetEvent::Reloaded`/`Removed` through `AddListener`). Implementations:
  - `EditorAssetManager`: `Scan()` (creates/repairs `.meta` files, resolves duplicate handles — the
    older `.meta` keeps its handle, renames unreadable ones to `.meta.corrupt`, deletes orphans,
    refreshes sub-asset tables of models whose content hash changed, using
    `Library/AssetDatabase.yaml`), hot reload by polling (`AssetFileWatcher`, background thread,
    changes reported after two equal polls; moves with or without the `.meta` keep handles; deleted
    files become `Missing`; edited `.meta` files re-import; file-level dependencies re-import a model
    when its `.bin` or images change), and `ImportAsset`, `ReimportAsset`, `CreateAsset`, `MoveAsset`,
    `DuplicateAsset`, `DeleteAsset`, `SetImportSettings`, `GetDependents`, `WriteRegistry` (the
    export step's `AssetRegistry.yaml`).
  - `RuntimeAssetManager`: reads `AssetRegistry.yaml` (the union of all `.meta` files plus paths),
    never reads `.meta` files, never writes, never watches.
  - `AssetManager` is the static facade over the active manager. Without a project it serves
    built-in and memory assets only. `Engine::Initialize` registers the importers and calls
    `Engine::OpenProjectAssets()` (`EngineSpecification::Assets`: `Auto` picks Runtime when the
    project folder holds `AssetRegistry.yaml`, else Editor); `EngineLayer::OnUpdate` calls
    `AssetManager::Update()` every frame (hot reload, per-frame import cache).
- Built-in assets use reserved handles below 1024 (`BuiltinAssets.h`), referenced as
  `Builtin/<Name>`: primitive meshes (Cube 1, Sphere 2, Plane 3, Quad 4, Cylinder 5, Capsule 6,
  Cone 7, Torus 8), `DefaultMaterial` 16, `White` 32 / `Black` 33 / `FlatNormal` 34 textures, fonts
  `Inter` 64 and `JetBrainsMono` 65, skies `DefaultSky` 96 (`kloppenheim_06_puresky_2k.hdr`),
  `StudioSmall` 97, `VeniceSunset` 98, generated sprite images `RoundedRectTexture` 40, `CircleTexture`
  41, `CheckmarkTexture` 42 and the sprites `Square` 48 (white, 1 pixel per unit), `RoundedRect` 49
  (9-slice border 16), `Circle` 50, `Checkmark` 51.
- **Importers** (`Asset/Importers`, CPU only, no global state, unit-testable): `AssetImporter`
  (name, version, type, extensions, settings schema, `UpdateSubAssets`, `Import(ImportContext&)`)
  registered in `AssetImporterRegistry` by type and extension — other modules register importers
  for their own types (the Audio module registers `AudioClip` for `.wav .flac .mp3 .ogg`). Settings
  are schema-driven (`ImportSettingInfo`: bool, int, float, choice, string, string list, asset map),
  normalized with warnings and written in schema order. Engine importers: textures (stb_image: PNG,
  JPEG, TGA, BMP; 8/16-bit; colour → `RGBA8_SRGB` or linear `RGBA16_FLOAT`, data → UNORM; `MaxSize`
  box downsampling; mipmaps are generated by the renderer; `SpriteMode` `Single` or `Grid` adds `Sprite`
  sub-assets — region, pivot, 9-slice border, pixels per unit — keyed `Sprite` or `Sprite<i>`, see
  `Design/UI.md` §4.2), HDR environment maps (RGBA16F, clamped to
  the half range), glTF 2.0 / GLB (cgltf; all triangle primitives → submeshes, strips/fans
  converted, sparse and normalized/quantized accessors, MikkTSpace tangents when absent,
  metallic-roughness materials with emissive strength, texture transform, alpha modes and
  double-sided, embedded/external/data-URI images, node hierarchy, optional cameras and
  `KHR_lights_punctual`, skins (skeletons, four joint influences per vertex) and animations
  (translation/rotation/scale, step/linear/cubic-spline; `Docs/Design/Animation.md` §3)), `.mat` materials, TrueType fonts (signed-distance atlas, kerning; `FontValidator` bounds-checks
  everything stb_truetype reads first), Lua
  scripts, scenes (`SceneAsset`, a reference loaded on demand), prefabs, and a `PluginAssembly`
  placeholder (registered by code as a memory asset until the plugin system owns it).
- **Import cache** (`Asset/Cache`, [`Design/AssetPipeline.md`](Design/AssetPipeline.md) §2): importers
  that opt in (`UsesImportCache`: textures, glTF, FBX, fonts, environment maps) keep their results in
  `Library/ImportCache/<xx>/<key>.mpa`. The key is the XXH3-64 of a text naming the artifact format
  version, the shared import code's version and the vendored libraries' versions, platform, importer
  and version, handle, type, sub-asset key, normalized settings, the
  sub-asset table and the source's size and hash; the artifact stores that text (exact match), the
  files the import read with their hashes and the files it looked for and missed
  (`ImportContext::ReadFile`/`RecordMissing` record them), its messages
  (replayed on a hit) and the object (`AssetCodecs`). Artifacts are length-, checksum- and
  structure-checked, deleted when damaged, trimmed least-recently-used above
  `ImportCacheMaxBytes` (4 GiB); `asset.cache`/`asset.clearCache`.
- **Texture compression** (`Asset/Texture/TextureCompression`, vendored bc7enc_rdo, `Design/AssetPipeline.md`
  §4): the `Compression` texture setting (`Project` by default, the project's own choice, or `None`, `Fast`,
  `Normal`, `High`; models: `TextureCompression`) stores BC7 (sRGB colour, linear data), BC5 (normal maps) or BC4 (model occlusion maps)
  blocks with a CPU-made mip chain (`TextureSpecification::MipLevels`); `ReadWrite` textures stay
  uncompressed. The renderer uploads the blocks, or decodes them to RGBA8 when the GPU has no BC
  support; `ForwardPBR.hlsl` rebuilds normal-map Z from X and Y.
- **Mesh reduction** (`Asset/Mesh/MeshSimplifier`, `Asset/Importers/ModelMeshSettings`, vendored meshoptimizer,
  `Design/AssetPipeline.md` §10): the model settings `MaxTriangles` and `LODLevels` simplify meshes at import
  and generate LOD levels as sub-assets (`Mesh<i>@LOD<n>`), which a placed model shows through LOD groups.
- **FBX** (`Asset/Importers/FbxImporter`, vendored ufbx, `Design/AssetPipeline.md` §6): `.fbx` files are
  Model assets with `Mesh<i>`, `Material<i>`, `Texture<i>`, `Skeleton<i>` and `Animation<i>` sub-assets
  like glTF: converted to right-handed, +Y up, metres (`FlipFacing` turns them about +Y), skinned meshes in
  bind space with glTF-style inverse bind matrices, every take baked to linear keys the Animator plays.
- **Archives and the virtual file system** (`Core/PackageArchive`, `Core/VirtualFileSystem`,
  `Design/AssetPipeline.md` §5): exported games carry `Game/Assets.mpak`; every reader of game data
  (importers through `ImportContext::ReadFile`, the registry, scenes, materials, controllers, scripts,
  audio including streams) goes through `VirtualFileSystem`, which serves mounted archives and falls back
  to disk. The runtime manager loads `Cooked/<handle>.mpa` artifacts before importing sources
  (`LoadCookedAsset`). Archives are untrusted input: ranges, sizes, paths and checksums are checked.
- **Background imports** (`AssetImportQueue`, `Design/AssetPipeline.md` §3): with import threads (the
  windowed editor: `EngineSpecification::AssetImportThreads`), `RequestAsset` queues importers that
  `SupportsBackgroundImport()` (textures, glTF, FBX, fonts, environment maps) on workers (one
  self-contained job per file and frame, a bounded queue
  and a main-thread backlog) and returns `nullptr` (state `Importing`) until `Update()` swaps the result
  in; finished jobs are applied in submission order, re-imports keep the old object until then, a file
  that changes again cancels its job, and closing the project cancels and joins. `GetAsset` stays
  synchronous; `ScopedSynchronousImports` makes exact renders (`view.screenshot`) wait.
  `asset.importStatus`, `asset.waitForImports`; the status bar shows the progress.
- `ModelInstantiator::Instantiate(scene, model, parent)` creates a root entity named after the
  model and one entity per node (transforms as in the file, `MeshRenderer` with the mesh and
  material sub-assets, `MaterialRemaps` applied, imported cameras never primary; skinned meshes get a
  `SkinnedMeshRenderer` whose `Bones` are the joint nodes' entities, and the root an `Animator`).
- GPU resources are created lazily by the renderer from CPU data through its
  `RenderResourceCache`, keyed by handle and version, so asset code runs in headless tests.
- References in YAML are written as the handle (`Mesh: 1234`); **a string path is accepted
  on load** (`Mesh: Assets/Models/Crate.glb#Mesh0`, `...#Mesh:Crate` by name,
  `Material: Assets/Materials/Red.mat`, `Builtin/Cube`), resolved through the active manager, so
  humans and AI agents can author files without looking up handles. A path that differs only in
  case resolves with a warning; a model path given for a mesh field resolves to its only mesh; in
  the editor a file written after the scan is registered on demand.

### 4.8 Renderer (`Melaphyre/Renderer`, `Platform/Vulkan`)

- **RHI**: NVRHI (Vulkan backend) on all platforms. `GraphicsDevice` owns the Vulkan
  instance/device/queues (created by our `Platform/Vulkan/VulkanDeviceManager`, Vulkan 1.3,
  `VK_KHR_portability_*` on macOS), the NVRHI device, the swapchain (windowed) or nothing
  (headless), frames in flight, and deferred resource release. Validation layers in Debug
  (and in tests); validation errors are routed to the log and counted (tests fail on any).
  Implementation-ready design: [`Design/Renderer-RHI.md`](Design/Renderer-RHI.md). As built:
  - `Engine::Initialize` creates the device when `EngineSpecification::Graphics` is set: windowed
    when the application has a window, else headless. `GraphicsRequired` (the apps: windowed runs
    only) decides whether a missing GPU fails start-up or just disables graphics.
    `GraphicsValidation` (Debug default, `--vk-validation`, `MP_VK_VALIDATION=1/0`) turns on the
    Khronos layer and NVRHI's validation wrapper; `MP_VULKAN_DEVICE` picks a GPU by name.
  - One device per process (`GraphicsDevice::Get()`): vulkan.hpp's dispatcher is global.
    `GraphicsDevice` is declared in `Renderer/` and implemented in
    `Platform/Vulkan/VulkanGraphicsDevice.cpp`, so no Vulkan or OS header reaches the Renderer.
  - Errors: creation returns `Result` plus a `GraphicsDeviceError` code. Every entry point that
    calls NVRHI runs through `RunGpuWork()` (`Renderer/GpuGuard.h`), which stops vulkan.hpp's
    `std::system_error` (device lost, out of memory) and marks the device lost; afterwards every
    call is a no-op and the application closes.
  - Resources: `GraphicsResources` builds descriptions with the engine's conventions (debug
    name, automatic state tracking); `GraphicsDevice` creates them, uploads through transient
    command lists (`UploadTexture`, `UploadBuffer`) and reads back synchronously
    (`ReadbackTexture` → `TextureReadback::ToRGBA8()`, `ReadbackBuffer`). `MipGenerator` fills mip
    chains with exact box filters (2D, arrays, cubes; sRGB in linear space).
  - Swapchain: BGRA8/RGBA8 UNORM (display-encoded), sRGB formats as fallback; FIFO with VSync,
    else IMMEDIATE → MAILBOX → FIFO; recreated on resize, out-of-date, VSync change; none while
    minimized. Two frames in flight, throttled with event queries.
- **Shaders**: HLSL in `Melaphyre/shaders/`, compiled at build time with the Vulkan SDK's
  `dxc` to SPIR-V (NVRHI register shifts t=0, s=128, b=256, u=384), embedded into the binary
  through a generated shader table. A manifest lists entry points and permutations
  (`Melaphyre/shaders/ShaderManifest.cmake`, `mp_shader()`); `ShaderLibrary` looks shaders up by
  name, stage and canonical permutation key ("NAME=VALUE" pairs in byte order, joined with ',').
  Include dependencies are tracked through dxc depfiles. Recipe: the `renderer` skill.
- **SceneRenderer** (one per viewport; Scene view, Game view, runtime, screenshots), forward
  rendering in linear HDR:
  1. Shadow maps: directional = 4-cascade CSM (stable, texel-snapped, cascade blending);
     spot = atlas tiles; point = cube shadows (capped count). **Soft shadows** via PCSS
     (blocker search + variable-size PCF, Poisson disk rotated per pixel).
  2. Depth + normal (+ entity ID in editor) prepass, reversed-Z `D32_FLOAT`.
  3. **SSAO**: GTAO-style horizon-based AO on depth+normals, half or full resolution,
     bilateral (depth-aware) denoise, multi-bounce approximation when applied.
  4. Opaque forward pass: Cook-Torrance GGX + Smith height-correlated + Schlick Fresnel,
     Lambert/Burley diffuse, metallic-roughness; base color/metal-rough/normal/occlusion/
     emissive maps; alpha mask; double-sided; **IBL** (split-sum: prefiltered specular
     cubemap + BRDF LUT + diffuse irradiance as SH9) with energy compensation; directional,
     point and spot lights from a structured buffer.
  5. Skybox (HDRI cubemap, rotation, intensity, blur via prefiltered mips).
  6. Transparent pass: blended meshes and particle emitters merged back to front by view depth
     (`ParticleRenderer`, §4.20).
  7. Post: bloom (13-tap down/up-sample chain), exposure (manual or histogram auto-exposure),
     tonemapping (ACES fitted, AgX, Khronos PBR Neutral, Reinhard), FXAA, output encoding.
  8. Overlays: screen-space text (SDF font atlas), debug lines (`Debug.DrawLine`), and in the
     editor: infinite grid, selection outline, light/camera/audio icons, collider wireframes,
     camera frustums.

  `Renderer2D` (one per SceneRenderer, `Renderer/Renderer2D.h`, design `Design/UI.md` §9) draws
  `SpriteRenderer`s after the transparent pass into the HDR target (depth tested, not written), sorted
  by sorting layer, order in layer, view depth (back to front), texture and hierarchy order, as
  instanced quads in one structured buffer with one draw call per run of a texture
  (`SceneRendererStats::Renderer2D`). It also draws the canvases (§4.18) after the screen text, in sort
  order, laid out at `SceneRendererOptions::UIScreenSize` (the size the UI hit-tests at; 0: the viewport's):
  `SceneRendererOptions::UI` = `Screen` (stretched over the viewport: the Game view at its size in every
  mode, so outside Play too; the runtime at its window's screen coordinates, which a HiDPI back buffer only
  magnifies), `World` (centred on the origin at 0.01 units per pixel, depth tested: the Scene view) or
  `None`. Images and texts become quads of one `UI.hlsl` pipeline (SDF text and radial fills by
  per-instance flags, masks by per-instance clip rectangles), batch-ordered by Unity's overlap-depth
  algorithm (up to 1024 commands per canvas) so a menu of one sprite sheet and one font draws in two or
  three batches. Without a camera nothing of the world is drawn, but the screen canvases still are.

  As built (design: [`Design/SceneRenderer.md`](Design/SceneRenderer.md)):
  - `Renderer::Init(device)` (called by `Engine::Initialize` after the device, and by the GPU test
    environment) creates the `RendererContext` every SceneRenderer shares: binding layouts, samplers,
    default textures, the BRDF LUT, the shadow maps (cascade array, spot atlas, point cube array),
    the `PipelineCache`, the `MipGenerator`, the `IBLProcessor` and the `RenderResourceCache`. It
    requires `imageCubeArray` and `shaderDemoteToHelperInvocation` and checks every format it uses
    (a start-up error names the missing capability). `Renderer::Shutdown()` runs before the device goes.
  - `RenderResourceCache`: GPU meshes (positions + a 52-byte attribute stream, 16/32-bit indices),
    textures (GPU mips, sRGB formats; CPU pixels released unless `ReadWrite`; oversized images halved
    on the CPU), materials (a constant buffer and a binding set, rebuilt when the material or one of
    its textures changes), environments (IBL, per asset version) and font atlases, keyed by handle and
    asset version. `AssetEvent`s invalidate entries, another active asset manager clears the cache, and
    entries stay alive until the frame ends. Missing assets fall back (default material,
    white/flat-normal textures, Inter, no IBL) and are reported once.
  - `SceneRenderer` API: `SceneRenderer(spec)` (size, `EditorView` for picking and outlines, quality
    `SceneRendererSettings`), `SetViewportSize`, `Render(scene, options)` (the primary camera) or
    `Render(scene, RenderCamera, options)` (the editor camera), `GetOutputTexture()` (RGBA8 UNORM with
    display-encoded colour, for ImGui), `BlitOutput(commandList, framebuffer)` (runtime present),
    `ReadPixels()`, `SaveScreenshot(path)` (PNG, atomic, works headless), `RequestPick(x, y, callback)`
    with `PollPicks()` (non-stalling readback through event queries) and the blocking `PickEntity(x, y)`
    (`RequestPickResult`/`PickAt` also name the submesh, the material slot, under the pixel),
    `GetDebugDrawList()`, `GetStats()`. `SceneRendererOptions` selects overlays (grid, icons, colliders,
    camera frustums, light gizmos, wireframe, selection outline, screen text, debug lines), the debug
    view, the content scale and time, per-frame material overrides (the editor's drag preview) and whether
    the frame answers waiting asynchronous picks (`ServePicks`; the editor's renders for commands do not). Each
    `Render()` records and submits its own command list, so several viewports render in one frame.
  - Scene data: `RenderScene` extracts in hierarchy order (inactive subtrees skipped) from the cached
    world transforms; the first active `SkyLight`, `Fog` and `PostProcess` apply. Colours are sRGB in
    components and converted on the CPU; a light's GPU colour is `pi * linear(Color) * Intensity`. Spot
    cone angles are half angles. `ShadowSoftness` scales the light size (sun 0.5 degrees, local lights
    5 cm; 0 = hard 1.5-texel PCF); `ShadowBias` and `ShadowNormalBias` are metres at a 1 cm shadow
    texel and scale with the actual texel size.
  - Instanced drawing ([`Design/Instancing.md`](Design/Instancing.md)): every mesh draw of every pass
    (shadows, depth, forward, transparent, selection outline, wireframe) is an instanced draw over the
    frame's instance buffers (`InstanceData`: world matrix rows, pick ID, flags; an instance index list
    per pass and shadow view). `InstanceBatcher` groups the visible items that share a mesh, submesh,
    material (where the pass binds it) and pipeline state, deterministically (generation keys, stable radix
    sort, allocation-free in steady state); blended items share a draw only with their neighbours in
    back-to-front order. `RenderSettings::Instancing` (`Renderer::SetRenderSettings`, Lua
    `Graphics.instancing`) turns batching off for comparisons; `SceneRendererStats` counts draw calls,
    batches, instances and triangles; renderers with `SceneRendererSpecification::GameView` publish them
    (`Renderer::GetGameStats`, Lua `Graphics.stats`, `view.getStats`).
  - GPU pass timings ([`Design/Profiler.md`](Design/Profiler.md) §5): every pass is recorded in a
    `RenderPassScope` (`Renderer/RenderPassProfiling.h`: a debug marker, a CPU scope and an NVRHI timer
    query), each `SceneRenderer`'s command list in one top-level pass named after its `DebugName`. The
    `GraphicsDevice` owns the `GpuProfiler`: queries only while the profiler records a frame, read back after
    an event query says the GPU finished their command list (`Resolve` at every `BeginFrame`, never
    waiting), delivered to the CPU frame that recorded them. Without timestamps (`GraphicsDeviceInfo::
    TimestampValidBits` under 32) or a device, frames have no GPU timings and say why.
  - Level of detail (Design/Instancing.md §5): `RenderScene::Extract` picks each active `LODGroup`'s
    level from the view's camera (`LODSelection::SelectLevel`: screen-relative height × `LODBias`, the
    first level reached, `MaximumLODLevel`, `ForceLOD`) and skips the renderers of the other levels in
    every pass, shadows included. `RenderSettings` (`Instancing`, `LODBias`, `MaximumLODLevel`) start from
    the project's `Rendering` settings (`Engine::ApplyProjectRenderSettings`: on opening a project, on a
    settings change and when play mode stops) and change at run time through `Graphics.*`.
  - Debug lines: `DebugDraw::Line/Ray/Box/Sphere` (process-wide, with durations; `EngineLayer` ages
    them), `SceneRenderer::GetDebugDrawList()` (one frame), and providers the engine installs for
    modules the renderer does not depend on: scripts' `Debug.Draw*` (`Renderer::SetScriptLineProvider`)
    and collider outlines (`Renderer::SetColliderLineProvider`).
  - Applications: the runtime renders its scene through a SceneRenderer and blits it to the
    swapchain (`--demo-scene` shows `CreateRendererDemoScene()`; there is no scene by default); the
    editor's Scene and Game views (`SceneViewPanel`, `GameViewPanel`) render the active scene through
    `EditorViewportService` (the Scene view with the `EditorCamera`, overlays and ID-buffer picking).
- **IBL preprocessing** on GPU when an environment map loads: equirect → cubemap, GGX
  prefilter (mip chain), SH9 irradiance, BRDF LUT (once). Cached per asset.
- **Picking**: `R32_UINT` entity-ID target in the editor; readback without stalls.
- **Screenshots**: any SceneRenderer output can be read back to an RGBA8 PNG
  (`stb_image_write`), in windowed and headless mode.
- **ImGui** renders through our own NVRHI backend (`ImGui/ImGuiRenderer`), supporting the
  dynamic font atlas protocol (`ImGuiBackendFlags_RendererHasTextures`) and user textures
  (viewport images: `ImGuiRenderer::RegisterTexture` every frame they are drawn).
  `ImGui/ImGuiLayer` (an overlay and the `UIFrameHost`) owns the context with docking, the GLFW
  platform backend, Inter + JetBrains Mono with an optional merged icon font (the editor's Font
  Awesome), and restyles on DPI changes. Configuration: `ImGui/ImGuiConfig.h` through
  `IMGUI_USER_CONFIG` (`IMGUI_DISABLE_OBSOLETE_FUNCTIONS`).

### 4.9 Physics (`Melaphyre/Physics`)

Jolt Physics 5.7 (design and verification log: [`Design/Physics.md`](Design/Physics.md)).
`PhysicsSystem` (global, static: Jolt's allocator, type registry, job system and the cooked
mesh-shape cache; initialized by `Engine::Initialize`) and a `PhysicsScene` (`ISceneSystem`
"Physics", `Order` 500, also in Simulate mode) per running scene. Jolt types never appear in
public headers; `Physics/Jolt/*` is private to the module.

- **Bodies** (Unity semantics): an entity with a `Rigidbody` owns one moving body holding its
  colliders and those of active descendants down to the next `Rigidbody`/`CharacterController`
  (Unity's attached rigidbody); several colliders form a compound, `Center` offsets included.
  An entity with colliders and no rigidbody above it is static: a static solid body and/or an
  always-active kinematic sensor for its triggers. `CharacterController` entities own a
  `JPH::CharacterVirtual` (its inner body makes them visible to bodies, triggers and queries).
  World scale is baked into the shapes. Inactive entities have no bodies.
- **Changes** take effect at the next fixed step, in UUID order (deterministic): added/removed
  components (EnTT construct/destroy signals), activation and reparenting (scene notifications: a
  step re-resolves only the entities reported since the last one), collider fields, scale and
  relative transforms (shape rebuilt in place, mass kept), `Rigidbody` fields, `Layer`.
  Destroying an entity removes its bodies right away.
- 32 layers with a symmetric collision matrix from the project settings
  (`PhysicsSettings::CollisionMasks`; `SetLayerCollision` at runtime). A rigidbody's colliders
  use the rigidbody entity's layer.
- **Stepping**: `OnFixedUpdate` runs after the scripts' (lower order). Dynamic bodies write
  their pose to the `TransformComponent` after each step; `Interpolate` bodies are written after
  the frame's steps, before the scripts' `OnUpdate`, interpolated with the scene's fixed-step alpha (up
  to one step behind, Unity-like), and show
  the simulated pose while the fixed steps run (`OnBeforeFixedUpdate`), so a script that adds a step's
  motion to its transform moves at the speed it asked for.
  Editing a dynamic body's transform teleports it (velocity kept); kinematic bodies follow
  transform edits with `MoveKinematic` and stop when no new target arrives. When a project is
  active its `FixedTimestep` becomes the scene's fixed step at Play/Simulate start.
- **API** on `PhysicsScene` (C++), and as reflection `MethodInfo`s on `Rigidbody` (`AddForce`,
  `AddForceAtPosition`, `AddTorque` with Unity force modes, `Get/SetVelocity`,
  `Get/SetAngularVelocity`, `MovePosition`, `MoveRotation`, `Sleep`, `WakeUp`, `IsSleeping`)
  and `CharacterController` (`Move(delta, deltaTime?)` → collision flags, `IsGrounded`,
  `GetVelocity`, `GetGroundVelocity`): queries `Raycast`, `RaycastAll`, `SphereCast`, `OverlapSphere`, `OverlapBox`
  with layer masks and trigger handling (deterministically sorted results), gravity get/set.
- **Contact events**: recorded lock-free on Jolt's threads, resolved and sorted on the main
  thread after each step and delivered to `IPhysicsContactHandler`s (`AddContactHandler`;
  scripting forwards them to Lua) as collision Enter/Stay/Exit and trigger Enter/Stay/Exit per
  pair of collider entities, with the body owners, point, normal (A→B), relative velocity and
  the estimated Enter impulse. Bodies falling asleep send no Exit (Unity). **Deviation:** when an
  entity is destroyed or deactivated the surviving side gets an Exit (Unity sends none); for a
  destruction it is delivered from the destroy notification while the entity is still valid.
  `SetContactEventMask` limits which events an entity wants (default: all).
- **Mesh colliders** get their triangles from a `MeshColliderProvider` the application connects
  to the asset system (`PhysicsSystem::SetMeshColliderProvider`, `InvalidateMeshCollider` on
  reload); non-convex meshes only on static and kinematic bodies (convex hull elsewhere).
- **Editor**: `ColliderWireframes.h` builds collider outlines from component data (solid,
  trigger, invalid) for the renderer's debug-line pass, for the whole scene or for one entity and what
  is below it (the editor's selection); `JointWireframes.h` adds joint anchors, axes and limit arcs.
  `PhysicsSetup.h` lists what an entity's physics components will do that is rarely meant (a Rigidbody
  nothing can touch, components a Character Controller ignores) for the Inspector's notes.
- **Joints** ([`Design/Joints.md`](Design/Joints.md)): `FixedJoint`, `HingeJoint` (limits, velocity
  motor, position spring), `SliderJoint` (limits, motor), `DistanceJoint` (range, soft spring),
  `PointJoint` and `SwingTwistJoint` components connect their entity's rigidbody to `ConnectedBody` or
  the world as Jolt constraints (`JoltSceneJoints.cpp`, synced each step after the bodies, in (entity,
  type) order). A constraint never outlives a body it uses (`DetachJointsOfBody` before any body is
  removed or reshaped); the connected side's frame survives rebuilds. `BreakForce`/`BreakTorque`
  compare the constraint's impulses over the fixed step; a break reaches `IPhysicsContactHandler::OnJointBreak`
  (Lua `OnJointBreak`, C# `Plugin.OnJointBreak`) and removes the component. `EnableCollision` false
  filters the pair (a counted `GroupFilter`). Reflection methods `IsConnected`, `GetForce`, `GetTorque`,
  `GetAngle`, `GetPosition`, `GetDistance`; editor commands `joints.create` and `joints.list`.

### 4.10 Audio (`Melaphyre/Audio`)

miniaudio 0.11 (`ma_engine` + our own `ma_resource_manager`; WAV, FLAC, MP3, Ogg Vorbis through
stb_vorbis). Design and measurements: [`Design/Audio.md`](Design/Audio.md); recipe: the `audio`
skill. miniaudio headers appear only in `.cpp` files and `Audio/Miniaudio/` (private).

- **`AudioEngine`** (static, main thread): `Init(AudioEngineSpecification)` /
  `Shutdown()` from `Engine::Initialize/Shutdown`. `Mode = Device` (default playback device,
  native rate and channels) or `Offline` (no device; `EngineSpecification::Headless` or
  `Audio = false`). Device failure never stops the game: the engine falls back to Offline with
  `AutoPump` (`EngineLayer::OnUpdate` → `AudioEngine::Update(ts)` renders and discards
  `ts · rate` frames, so sounds advance with game time; at most 1 s per frame). A host whose game
  frames are not its application frames holds an `AudioGameClock`: `Update` then does nothing and the
  host calls `AdvanceGameClock(dt)` after each game frame. The editor does (`EditorContext`, whose
  `play.step`/`play.wait` run many play frames in one application frame), so audio time is play time
  there; `IsDrivenByGameClock()` makes `AudioSystem` keep a paused scene's bus running (no frames, no
  time) so stepped frames are heard and one-shots finish. With a device, paused play mode stays silent
  (the bus stops) and real time drives the mixer. Tests drive an
  Offline engine with `Render(span<float>)` and `ManualJobProcessing` (stream jobs run inside
  `Render`, no threads: fully deterministic). Master volume (clamped [0, 1]), `MaxVoices`
  (default 256; more are refused with one warning), live voice count, backend/device names. Files
  are opened through a UTF-8 VFS over `std::filesystem` (miniaudio's default VFS breaks non-ASCII
  paths on Windows).
- **`AudioClip`** (`Audio/AudioClip.h`): immutable; decoded f32 samples at the file's own channel
  count and rate (voices resample), or a streamed file reference plus `AudioClipInfo` (format,
  channels, rate, exact length). `AudioClipLoader` is the importer: `ReadInfo`, `Decode` (from
  memory), `Load(path, AudioClipLoadSettings)` and `Load(path, settings, importedInfo)` for
  exported games (streamed clips then never touch the file before playing). Load types `Auto`
  (stream when the decoded size exceeds `StreamingThresholdBytes`, default 1 MiB),
  `DecompressOnLoad` (≤ 1 GiB), `Streaming`. The format is sniffed (extension = first guess).
- **Clip lookup**: `AudioSourceComponent::Clip` handles are resolved through
  `IAudioClipProvider::GetAudioClip(handle)` set with `AudioEngine::SetClipProvider` (the asset
  manager at integration; `AudioClipLibrary` maps handles to memory clips or files for tests and
  tools). Missing clips are warnings (once per source and clip), never errors.
- **`AudioSystem`** (`ISceneSystem` "Audio", order 900, not in Simulate mode; updated in
  `OnPostUpdate`, after the final transform update): Unity `AudioSource` semantics — `Play`
  (restarts; resumes a paused source), `Pause`, `UnPause`, `Stop` (rewinds, ends one-shots),
  `IsPlaying`, `GetTime/SetTime` (setting before `Play` sets the start), `PlayOneShot(clip,
  volumeScale)` (follows the source), scene-owned `PlayClipAtPoint(clip, position, volume)` and
  `PlayClip(clip, volume)`. `PlayOnAwake` runs at the first update after a source becomes live
  (runtime start, created or re-activated), so scripts can set the clip after `AddComponent`.
  Inactive, destroyed or removed sources stop at once; assigning another clip stops the source.
  Invalid component values are clamped with one warning per source. The AudioSource methods are
  `MethodInfo`s (`Play Pause UnPause Stop IsPlaying PlayOneShot GetTime SetTime`) registered in
  `Audio/AudioComponentRegistration.cpp` with the components.
- **Spatialization**: the miniaudio listener stays at the origin facing −Z; each voice gets its
  position in listener space (`Rᵀ(p − l)`), so any listener orientation (also looking straight
  up) is exact. Listener = first active `AudioListenerComponent` (several: first in hierarchy
  order, one warning), else the primary camera, else the origin (one warning); its `Volume`
  scales the scene. `Logarithmic` = inverse distance `min/d` (held beyond `MaxDistance`),
  `Linear` = silent at `MaxDistance`; a centred 3D sound plays at half amplitude per stereo
  channel. Doppler uses the velocity relative to the listener (world-space deltas rotated into
  listener space, clamped to half the speed of sound / level, zero after a jump > 10 m).
- **Threads**: everything above runs on the main thread. miniaudio's audio thread mixes and its
  job thread decodes stream pages; the engine touches no engine state from either (the log
  bridge is thread-safe). End of playback is polled on the main thread (`ma_sound_at_end`), so no
  engine code runs in miniaudio callbacks. Each scene's voices feed a passthrough bus node per mixer
  bus they use: pausing the scene stops its buses (voices freeze in place), runtime stop destroys every
  voice.
- **Mixer** ([`Design/AudioMixer.md`](Design/AudioMixer.md)): `AudioMixer` (static) builds the project's
  `Audio` buses (Master with Music, Effects, Voice and UI by default; parent, volume in dB, mute, solo,
  low-pass/high-pass/delay effects) as nodes in the engine's graph: each bus is an input node, its
  enabled effects and a gain node feeding its parent. `AudioSourceComponent::OutputBus` and the
  one-shots' bus argument pick a bus (unknown: Master, one warning). Runtime volumes (with fades in
  unscaled time), mutes, solos and effect parameters belong to the process (they outlive `Scene.Load`;
  the editor reconfigures at play stop); Lua `AudioMixer`, C# `Melaphyre.AudioMixer`, `audio.*` commands
  and Project Settings ▸ Audio. No reverb: miniaudio's core has none.

### 4.11 Scripting — Lua (`Melaphyre/Scripting`)

Lua 5.4 (compiled as C++, so Lua errors unwind C++ frames) with sol2 for bindings. The
implementation design is `Docs/Design/Scripting.md`; the script-facing reference is
`Docs/ScriptingAPI.md`.

- **One sandboxed `lua_State` per running scene** (`ScriptSystem`, an `ISceneSystem` registered as
  "Scripting" with order -100, so scripts' fixed update runs before physics). It is created when the
  first script needs it and closed at `OnRuntimeStop`: every Play starts fresh. A per-state memory
  cap and a per-call instruction budget (`ScriptSettings`) turn runaway scripts into script errors;
  the project's `Scripting` settings set them (`Engine::OpenProjectAssets` →
  `ScriptEngine::ApplyProjectSettings`).
- **Sandbox**: scripts never see the real globals (sol2 keeps internals there). Each chunk gets its
  own environment falling through to a whitelisted `Sandbox` table: base functions, `coroutine`,
  `string` (no `dump`), `table`, `math`, `utf8`, `os.time/clock/date` (C89 formats). No `io`,
  `debug`, `package`; `load` is text-only; `require` is the engine's own and resolves only
  `Assets/…/*.lua` through the script asset provider (case-exact). Engine namespaces and types are
  read-only with locked metatables. A fixed string-hash seed (`vendor/Implementation/LuaUserConfig.h`)
  makes `pairs` order reproducible; `math.random` is seeded per scene and the seed is logged.
- **Errors** are `ScriptError { Message, File, Line, Traceback, Context }` with full chunk paths. An
  error faults only the instance it ran for (no further callbacks, coroutines stopped, one log line);
  the engine never aborts. Every engine→Lua call is protected; bindings never let C++ exceptions or
  Lua errors escape.
- **Script sources** come from `IScriptAssetProvider` (`ScriptEngine::SetAssetProvider`): handle →
  `{ Path, Source }`, path → handle, prefabs for `Scene.Instantiate`, and change notifications that
  drive hot reload (`ScriptDefinitionCache`: edit-mode schemas and errors per script, re-evaluated
  with every script that requires a changed one; playing scenes keep their version until the next
  Play). Tests use `InMemoryScriptAssetProvider`; the asset manager provides the real one.
- **Extension point**: modules add Lua bindings with `ScriptEngine::AddBindingModule({ name,
  Register(LuaApiBinder&) })`; each new state runs them after the built-in API. Component methods
  need no Lua code at all: `MethodInfo`s registered in reflection appear on component proxies.
- **API registry**: every binding goes through `LuaApiBinder`, which binds with sol2 or the C API and
  records signature, description and coverage ids. From it the tests generate
  `Melaphyre/Resources/Scripting/melaphyre.d.lua` (LuaLS annotations) and the reference section of
  `Docs/ScriptingAPI.md`, check that both are current, check that the bound surface matches the
  registry, and **fail if any function or property is not exercised** by the Lua tests in
  `Melaphyre-Tests/Lua/` (a describe/it/expect harness run inside a playing scene).

A script returns a behaviour table (Unity's MonoBehaviour):

```lua
local Player = {}

Player.Properties = {           -- shown and editable in the Inspector, saved in the scene
	speed = 5.0,
	jumpImpulse = { default = 6.5, min = 0, max = 20, tooltip = "Upward impulse" },
	target = { type = "Entity" },
	tint = Color(1, 0.5, 0, 1),
}

function Player:OnCreate() end          -- Awake
function Player:OnStart() end           -- before the first update
function Player:OnUpdate(dt) end
function Player:OnFixedUpdate(dt) end
function Player:OnLateUpdate(dt) end
function Player:OnEnable() end
function Player:OnDisable() end
function Player:OnDestroy() end
function Player:OnCollisionEnter(collision) end   -- collision.entity, .point, .normal, .impulse
function Player:OnCollisionStay(collision) end
function Player:OnCollisionExit(collision) end
function Player:OnTriggerEnter(other) end
function Player:OnTriggerStay(other) end
function Player:OnTriggerExit(other) end

return Player
```

`self.entity`, `self.transform` are set before `OnCreate`; properties are copied into `self`
(numbers are Float unless declared `Int`; the Inspector orders them by `order`, then by name).
Overrides stored in `ScriptComponent.Scripts[i].Properties` are converted to the declared types
(`ScriptPropertySchema::CoerceOverride`, also used by the Inspector and remote control). Use
`self:IsEnabled()/SetEnabled()` (no `enabled` field).

API surface (namespaces PascalCase and called with `.`, functions PascalCase, properties camelCase):
`Vec2/Vec3/Vec4/Quat/Color` (operators, static helpers and constants), `Mathf`, `Time`, `Input`
(`GetKey/GetKeyDown/GetKeyUp`, mouse, gamepads, `GetAxis(name)` over the Value input actions, enums
`Key`, `MouseButton`, `GamepadButton`, `GamepadAxis`), `InputActions` (named actions, map flags,
binding overrides and interactive rebinding; §4.22), `Debug` (`Log`, `LogWarning`, `LogError`, `DrawLine`,
`DrawRay`, `DrawWireBox`, `DrawWireSphere` → `ScriptSystem::GetDebugLines()` for the renderer),
`Scene` (`CreateEntity`, `DestroyEntity`, `Instantiate`, `FindEntityByName`, `FindEntitiesWithTag`,
`GetEntityByID`, `GetRootEntities`), `Entity` (identity, active, hierarchy, components by name,
`GetScript`, `AddScript`, `SendMessage`, `Destroy(delay)`), `Transform` (Unity-style world and local
values, `Translate`, `Rotate`, `LookAt`, point/direction conversions), components (every reflected
field generically, camelCase, plus `MethodInfo` methods), `Coroutine` waits with
`self:StartCoroutine`, `Application` (`isEditor`, `platform`, `isPlaying`, `Quit` →
`ScriptEngine::SetQuitHandler`), `Prefs` (persistent key/value store per project, the editor's Play mode apart from the player's, in the user data
directory), `print` and `require`. Entity and asset IDs are decimal strings (64-bit IDs do not fit
Lua numbers exactly). Built-in binding files also cover the modules Scripting depends on:

- `Physics` (`Raycast`, `RaycastAll`, `SphereCast`, `OverlapSphere`, `OverlapBox` over
  `PhysicsScene`, results as `RaycastHit` tables `{ entity, body, point, normal, distance }`; layer
  masks as integers, layer names from the project's physics settings or arrays of names;
  `RaycastPlane` geometry; `gravity`, `queriesHitTriggers`).
- `Audio` (`PlayClipAtPoint`, `PlayOneShot` (2D) through the scene's `AudioSystem`; `masterVolume`).
- `Camera` (`main` = the primary camera's entity; `ScreenToWorldRay` → `{ origin, direction }`,
  `WorldToScreenPoint`, `ScreenToWorldPoint`) on `CameraProjection` (Scripting), which uses
  `Math/Projection.h` and never the renderer. Screen points are pixels from the top-left corner, like
  `Input.mousePosition`. Registered before the component bindings: the component is
  `CameraComponent` in the docs.
- `Assets` (`Find`, `Load`, `CreateMaterial`) and `Material`: every material reference reaches Lua
  as a `Material` with all PBR properties of `MaterialProperties`. Writes edit the asset in place
  and call `MarkAssetModified` (the renderer compares versions). Project and built-in materials are
  read-only from scripts; copies (`Assets.CreateMaterial`, `MeshRenderer:GetMaterialInstance` with
  Unity's clone-once-per-renderer-slot semantics, plus `GetMaterial`/`SetMaterial`) are memory assets
  owned by the scene's `ScriptSystem` (`ScriptMaterials`) and removed when it stops. Lua-only
  component methods like these are bound with `LuaApiBinder::ComponentMethod`.
- `Screen`, `Scene.Load`, `Application.targetFrameRate`: **host services** on `ScriptEngine`, which
  the runtime player and the editor implement: `SetScreenSize` (window or Game-view pixels; default
  the project's player resolution, else 1280 x 720), `SetCursorHandler` (`Screen.cursorVisible`,
  `Screen.cursorLockMode`), `SetSceneLoadHandler` (a validated Scene asset; the host switches after
  the frame, never inside the call; without a host `Scene.Load` raises "no scene host is
  installed"), `GetTargetFrameRate`, and `ResetHostRequests` for when Play stops (these requests
  survive scene switches). `Application.version` is the project's `Version` setting and
  `Application.engineVersion` the engine's; `Time.inFixedTimeStep` (`Scene::IsInFixedUpdate`) is true
  while `OnFixedUpdate` runs, so `CharacterController:Move` without a `deltaTime` covers one fixed step
  there and the frame elsewhere.

`Plugins.Call` is added by the C# plugin module through a binding module.

- **Lua debugger** (`Scripting/Debug`; `Design/LuaDebugger.md`): `LuaDebugger::Get()` (process-wide,
  main thread) holds line breakpoints by script path (conditions, hit conditions, logpoints; bound to the
  next line with code, `Lua/LuaInternals` reads the compiled prototypes), exception filters (uncaught /
  all, through the sandbox's own `pcall`/`xpcall`), pause and stepping (calls, returns, tail calls, errors,
  coroutine waits), and the inspection of a stop (threads, frames with entity and behaviour, scopes,
  variables, evaluation on an isolated thread with its own budget). Every running scene's `LuaContext`
  registers; `LuaContext::Hook` is the one `lua_Hook` of every thread (count events → `LuaBudget`,
  line/call/return → the debugger), and without breakpoints or a step only the count event is set. A stop
  runs the host's loop (`ILuaDebugHost`) inside the hook: the game is frozen mid-frame while the editor or
  the player keeps its UI and servers going; the state's gate refuses engine calls into scripts meanwhile
  (`InspectionScope` reads excepted) and an abort gate ends every script at once when play stops while
  stopped. `Debug.Break()` stops at the caller. `DebugAdapter`/`DebugAdapterServer` speak the Debug
  Adapter Protocol on 127.0.0.1 (off by default).
- **Tweens** (`Scripting/TweenRunner`, `Bindings/TweenBindings.cpp`; `Design/Animation.md` §10.2):
  `Tween.To(target, key, to, seconds, options)` and `Tween.Value(...)` animate numbers, vectors, colours
  and rotations with Penner's easings (`Math/Easing`), delays, loops and yoyo, on scaled or unscaled
  time; one runner per running scene's `ScriptSystem`, updated after the coroutines. Writes go through
  the target's `__newindex` (component writes notify systems); a failed write stops the tween.
- **Profiling** ([`Design/Profiler.md`](Design/Profiler.md) §4.1, §10): `ScriptSystem::ScopedCall` wraps every
  call into a behaviour (lifecycle methods, collisions, triggers, joint breaks, messages, coroutine resumes):
  a profiler scope `<Class>.<Callback>` (cached per class, the script asset as its source, the entity's UUID
  as its context) and the extent of the script's markers. `Profiler.BeginSample`/`EndSample`/`Sample` pair
  inside one callback whether or not the profiler records; samples a callback leaves open end when it
  returns, with one warning per script and sample. No Lua hook is used (the debugger owns `lua_sethook`).

### 4.12 Plugins — C# (`Melaphyre/Plugins`, `Melaphyre-ScriptCore`)

.NET hosted through `nethost` (linked statically) → `hostfxr` → `load_assembly_and_get_function_pointer`
with `[UnmanagedCallersOnly]` entry points (Docs/Design/CSharpPlugins.md). `Melaphyre.ScriptCore.dll`
targets `net10.0` with `RollForward=LatestMajor` (runs on .NET 10 or any newer runtime) and is built by
CMake with `dotnet build` into `<bin>/<Config>/DotNet/` next to its `runtimeconfig.json`.

- `DotNetHost`: one runtime per process, started on demand (only when something loads a plugin), never
  unloaded. It checks both interop tables' `Version`/`Size` (`InteropVersion`), routes hostfxr's error
  writer into the log, and fails with a clear error (missing runtime, files, framework) instead of
  crashing.
- Interop: two blittable C function tables, `NativeApi` (engine functions plugins call: log, entities,
  world transforms, reflection-driven component JSON and methods, input, time, raycasts, registration,
  the scene's network through `InvokeNetworkJson`) and `ManagedApi` (load/unload plugins, scene
  lifecycle, handler invocation, network events: `PluginNetworkBridge` → `OnNetworkEvent`). UTF-8 strings with
  lengths; results through `WriteStringFn` callbacks; status codes, never exceptions. Every native
  function validates its input; every managed entry point catches every exception. The NativeApi is
  main-thread only (logging excepted; ScriptCore throws on other threads).
- Managed API: `Melaphyre.Plugin` (`OnLoad`, `OnUnload`, `OnSceneStart`, `OnSceneStop`,
  `OnUpdate(float)`, `OnFixedUpdate(float)`), `Log`, `Scene`, `Entity` (UUID handle, world position and
  rotation), `ComponentProxy` (fields by serialized name through System.Text.Json, methods), `Input` +
  `Key` (mirrors `KeyCodes.h`, test-enforced), `Time`, `Physics.Raycast`, `PluginJson`, `Profiler` (markers,
  the recording switch, the last frame's times; the loader times every plugin callback as
  `<Plugin>.<Class>.On<Callback>`; [`Design/Profiler.md`](Design/Profiler.md) §10), and the
  extension points `EditorCommands.Register(action, description, schemaJson, handler)` (registered as
  `plugin.<plugin>.<action>` in the `PluginRegistry`, which the command layer exposes to RPC/CLI/MCP)
  and `ScriptBridge.Register(name, func)` (Lua: `Plugins.Call(name, ...)`, `Plugins.Has(name)`).
- Plugins act on the **context scene**: the scene whose callback runs, else the playing scene, else the
  editor's edit scene (`PluginManager::SetEditScene`); `Plugins.Call` uses the calling script's scene.
- Each plugin assembly loads from memory into its own collectible `AssemblyLoadContext` (ScriptCore
  always resolves to the engine's copy). Unloading calls `OnUnload`, drops the plugin's handlers and
  registrations, clears framework reflection caches (the `MetadataUpdateHandler`s) and verifies the
  collection with a bounded `WeakReference` loop (a warning names a leaking plugin). Exceptions in scene
  callbacks are logged with the plugin's name and disable that instance's callbacks until reload.
- `PluginManager`: edit mode builds `Plugins/<Folder>/<Name>.csproj` with `dotnet build` into
  `Library/Plugins/<Name>/` (intermediates in `Library/PluginBuild/`), loads them, and while no scene
  plays rebuilds changed plugins (fingerprints checked once a second) before swapping them in; a failed
  build keeps the old version. Runtime mode loads the prebuilt `Library/Plugins/*`. `PluginSystem`
  (`ISceneSystem`, order −50: after Lua, before physics; not in Simulate) forwards the scene lifecycle.
- The Lua `Plugins` namespace and the scene system exist in every build, so the scripting API does not
  depend on .NET. When .NET is unavailable (no SDK at build time, no runtime at run time) the engine runs
  without plugins and says so once.

- Typed wrappers over `ComponentProxy.Invoke`: `Animator` (states, parameters, crossfades, bones, root
  motion; `Design/Animation.md` §10.1).
- Engine services without NativeApi entries of their own go through one generic function,
  `InvokeEngineJson("<Service>.<Function>", argumentsJson)` (interop version 3;
  `Plugins/PluginEngineFunctions`): `InputActions` (§4.22), `AudioMixer` (§4.10), `NavMesh` (§4.23), and `Scene`, `Entity` and `Prefs`
  (`Plugins/PluginSceneFunctions`: queries, hierarchy, tags, activation, prefabs, scene loading, preferences).

### 4.13 Project (`Melaphyre/Project`)

A project is a folder:

```
MyGame/
├─ MyGame.mproj          YAML: name, version, start scene, asset dir, player + physics + scripting + tag/layer settings
├─ Assets/               scenes, prefabs, materials, models, textures, audio, scripts (+ .meta)
├─ Plugins/              optional C# plugin projects
└─ Library/              machine-local cache, editor session file, imgui layout (ignored)
```

`ProjectSettings`: `Player` (window title, width, height, fullscreen, vsync, resizable,
`HeadlessFrameRate`: the frame rate of headless runs, default 60, 0 = as fast as possible, at most
`MaxFrameRate` = 1000), `Physics` (gravity, fixed timestep, 32 layer names, collision matrix),
`Scripting` (Lua limits), `Network` (port, bind address, max clients, tick and send rates, interpolation
delay, timeout, message size and rate limits; §4.19, `NetworkSettings::Validate`), `Input` (action maps;
§4.22), `Audio` (mixer buses, volumes and effects; §4.10, `AudioMixerSettings::Validate`), `Tags`,
`StartScene`.

### 4.14 Editor (`Melaphyre-Editor`)

Unity 6–style dark editor built with ImGui docking:

- Default layout: toolbar (top: transform tools Hand/Move/Rotate/Scale (Q/W/E/R), pivot/global,
  snapping; centre: Play/Pause/Step; right: layout menu), **Hierarchy** (left), **Scene** and
  **Game** views (centre tabs), **Inspector** (right), **Project** and **Console** (bottom).
- Scene view: editor camera (RMB + WASD/QE fly with speed scroll, Alt+LMB orbit, MMB pan,
  wheel zoom, F frames selection), gizmos (ImGuizmo: translate/rotate/scale, local/world,
  snapping with Ctrl), click selection through the ID buffer, drag-and-drop assets into the
  view, camera previews, overlays toggles (grid, icons, colliders, wireframe).
- Hierarchy: tree, drag-and-drop reparent/reorder, rename (F2), multi-select (Ctrl/Shift),
  context menu (Create Empty, 3D Object ▸ primitives, Light ▸, Camera, Audio ▸, UI Text,
  Duplicate Ctrl+D, Delete, Create Prefab, Unpack Prefab).
- Inspector: entity header (active, name, tag, layer), component cards (collapse, enable,
  context menu: Reset, Remove, Copy/Paste values), Add Component (searchable, categorized),
  script properties, asset inspectors (material editor with preview, texture and model
  import settings, audio clip preview, animator controllers), the Animator's preview (edit mode) and
  live state machine (play mode).
- Project window: folder tree + asset grid with thumbnails, create menu (Folder, Scene,
  Material, Lua Script, Prefab), rename/delete/duplicate, reveal in file browser, drag into
  scene/inspector fields, search.
- Console: log list with severity filters, collapse, search, clear on play, click for details,
  script errors with file:line.
- Windows: Lighting (environment, post-processing defaults), Project Settings, Build
  (export), Poly Haven HDRI browser (search, preview, download into `Assets/HDRI`),
  Preferences, Profiler (Window > Analysis, Ctrl+7: a CPU/GPU frame-time graph stacked by category,
  hierarchy, timeline, GPU passes, counters and slowest scripts of the selected frame; record, pause,
  capture, save and load through `profiler.*`; [`Design/Profiler.md`](Design/Profiler.md) §8).
- Play mode: scene copy, tinted UI, Pause/Step, stop restores the edit scene exactly.
- **Undo/redo for every edit**, snapshot-based (serialized before/after state of the affected
  entities/assets), merged for continuous drags.
- All edits go through the **command layer** (below); the UI never mutates the scene directly.

As built (design: [`Design/Editor.md`](Design/Editor.md); recipe: the `editor-ui` skill):

- `UI/EditorUI` (windowed editor only) owns the panels (`Panels/*Panel`, each an `EditorPanel` with a
  fixed `###` window ID), the `ShortcutRegistry`, the `CommandQueue`, the `LayoutManager`, the
  `FileDialog`, the `ThumbnailCache` and the prompts, and implements `IEditorUiService`
  (`editor.screenshot`, `editor.openWindow`, `editor.setLayout`). `EditorLayer` hosts it through
  `IEditorUiHost` (ImGui textures, frame capture, style refresh, cursor capture, closing and restoring
  the window), so the headless UI test harness drives the same code with a null texture backend.
- Panels: `OnDraw` runs while the window is visible; `OnNotDrawn` runs on every other frame (closed,
  collapsed, a hidden tab), where a panel ends whatever only lasts while it is drawn: drags, merge
  sessions, input ownership, cursor captures and held commands. Focus requests wait while a modal popup
  is open (focusing a window would close it).
- Edits: panels call `EditorUI::Enqueue` (scene and asset commands run in submission order after every
  panel drew, `CommandQueue::Flush`, at most 10,000 per frame) or `Execute`/`Run` (selection and view
  state, at once). Continuous widgets pass a merge key per activation (`BeginMergeSession`/
  `EndMergeSession`) or send one command when the gesture ends (Project Settings), so a drag is one
  undo entry and a cancelled drag none; material edits during a drag are sent at most every 0.1 s.
  Failures become notifications (`EditorContext::GetNotifications`). Widget IDs include the inspected
  target, so text typed for one entity never lands on the next one selected.
- Pure models carry the logic and are unit-tested: `HierarchyModel`, `InspectorModel`,
  `ProjectBrowserModel`, `ConsoleModel`, `GizmoMath`, `EditorCamera`, `FileDialogModel`,
  `ShortcutRegistry`, `DragDropPayloads`, `Theme`, `EditorPreferences` and `EditorState` (YAML).
- Look: `UI/Theme` ("Melaphyre Dark" tokens; every `ImGuiCol` assigned; play-mode tint; DPI x the UI
  scale preference through `ImGuiLayer::SetStyleProvider`), Inter Regular/SemiBold/Bold and JetBrains
  Mono with Font Awesome merged (text fonts exclude the icon range).
- Persistence: `<project>/Library/EditorLayout.ini` (dock layout, `io.IniFilename` stays null),
  `<project>/Library/EditorState.yaml` (open windows, tools, snapping, scene camera, view options, Game
  resolution, browser and console state; the viewport service owns the view options and the Game
  resolution, so `view.setOptions`/`view.setGameResolution` from a remote client stick and are saved),
  `<user data>/Preferences.yaml` (UI scale, tint, camera fly speed, shortcuts, external script editor,
  recent projects; written when an edit ends). Switching projects saves the old project's files first.
- The transform gizmo is ImGuizmo with `EditorCamera::GetGizmoProjection()` (conventional, finite far),
  never the renderer's reversed-Z projection; drags submit `entity.setTransform` per root entity from the
  drag's start state (`GizmoMath::Apply`: mirrored scales keep their orientation, move and rotate keep
  the scale exactly) in one merge session, which ends when the targets or the scene change or the view
  stops drawing. The orientation gizmo is the editor's own widget.
- Game view input: while playing, unpaused and the view visible and focused, window events go to the
  play session's `InputState` (mouse positions in render-target pixels). Cursor capture is arbitrated by
  `EditorUI::SetCursorCapture` (clients: the Scene camera's mouse look, the game's cursor lock): the
  game's lock also sets `ImGuiConfigFlags_NoMouse` and claims the mouse keys, so clicks reach only the
  game; Escape frees it, a click in the view locks again, and focus loss, a hidden view or Stop end it.
- Shortcuts (`ShortcutRegistry`, rebindable in Preferences): Play, Pause and Step route over focused
  widgets (`RouteOverFocused`), the other global ones `RouteGlobal`, panel ones from their own window
  (`ProcessScope`); none run while a modal popup is open or a chord is being captured. Rename is the
  "Edit/Rename" action (F2), consumed by the focused Hierarchy or Project browser.
- **Debugger window** (`Panels/DebuggerPanel`, `Design/LuaDebugger.md` §7.3): toolbar (Continue F5, Pause
  F6, Step Over F10, Step Into F11, Step Out Shift+F11, break on errors), a read-only source view with the
  current line and click-to-toggle breakpoints (F9), call stack, variables, watches and breakpoints; double
  clicks on scripts (Project) and error rows (Console) show them there. While the game is stopped the
  editor runs nested frames inside the stopped script (`EditorLayer::PumpWhileStopped`,
  `Application::RunNestedFrame`); the UI's command queue is flushed between frames
  (`EditorUI::FlushCommands`) so Play, Step and Stop can stop in scripts while the UI keeps drawing.
- Quitting (window close, File > Exit): Play stops first, then the unsaved-changes prompt; a second close
  while it waits quits at once with a recovery file. Scripts open in the external editor command
  (`{file}`/`{line}` placeholders); with none, `.lua`/`.cs` files open in the system's editor for them
  (the "edit" verb, never a program that would run them).

### 4.15 Command layer and AI control (`Melaphyre-Editor/src/Commands`, `Editor`, `Remote`, `Melaphyre-Cli`)

Design: `Docs/Design/RemoteControl.md`. The editor's state, every command and the editor UI live in
`Melaphyre-EditorLib` (only `EditorApp.cpp` is outside), so the GUI, the headless editor, the CLI and
the tests share it; the UI only runs in the windowed editor.

- **EditorContext** (`Melaphyre-Editor/src/Editor`): the open project and scene, dirty state,
  selection, the play state machine (Edit, Playing, Paused, Simulating, SimulatingPaused; play runs
  a `Scene::Copy` and `play.stop` restores the edit scene byte for byte), injected game input
  (`PlayInput`, swapped in with `Input::SetActiveState`), the edit-mode Lua state, recovery files
  (`Library/Recovery`) and the `IViewportService` seam for `view.*` (`Viewport/EditorViewportService`
  on the SceneRenderer, installed in the windowed editor and in headless editors with a GPU; without it
  those commands answer `ViewUnavailable`). Play mode hosts the game scripts: `ScriptEngine` screen size
  (the Game view's pixels), cursor requests (forwarded to the Game view) and `Scene.Load` (the play copy
  is replaced between frames; the edit scene never), reset when play stops. The project's C# plugins
  load when it opens; their edit-mode context scene is the edited scene.
- **UndoSystem**: snapshot-based. A command records what it is about to change
  (`CommandContext::Touch`, `TouchFile`, `TouchImportSettings`, `TouchProjectSettings`); the
  transaction keeps before/after snapshots of entities (reflection values plus the exact transform),
  files with their `.meta`, import settings and project settings. Consecutive commands with the same
  merge key merge (drags), nested transactions fold into their parent (`editor.batch`), a failed
  command rolls back. Play mode has its own history, discarded at stop. Limits: 1,000 entries,
  256 MiB.
- **CommandRegistry**: named commands (`family.action`) with a title, summary, description, JSON
  Schema (2020-12 subset with shared `$defs`) for parameters and result, flags (`Undoable`,
  `ReadOnly`, `Destructive`, `RequiresProject`, `NonTransactional`, `Network`, ...), a play-mode
  policy, the errors it can return and examples. `Execute` validates parameters against the schema
  (errors list `{pointer, message}` with "did you mean"), checks project and play state, wraps the
  handler in an undo transaction and turns exceptions into `InternalError`; untrusted input never
  crashes the editor. `editor.commands` returns the catalogue and `Docs/EditorCommands.md` is
  generated from it (`Melaphyre-Editor --dump-commands-md`; a test fails when it is stale).
- Families (160 commands): `editor.*` (info, commands, describe, undo, redo, history, select,
  batch, notify, quit), `project.*`, `scene.*`, `entity.*`, `component.*`, `asset.*`,
  `material.*`, `prefab.*`, `animation.*` (animator controllers, play-mode Animators, the edit-mode
  preview; Design/Animation.md §11), `play.*` (start, stop, pause, step, state, wait), `input.*` (keys,
  mouse, scroll, gamepad, frame-scheduled sequences), `log.*`, `lua.*` (exec in the edit or play
  context, check, attach, detach, setProperty, api), `view.*` (screenshot, scene camera, frame, options, Game resolution, pick),
  `hdri.*` (Poly Haven through `curl`), `build.*` (export with `GameExporter`, run an export),
  `ui.*` (create, layout, setAnchors, setRect; §4.18), `network.*` (status, start, connect, disconnect
  of the play scene's session, launchClient: a headless game process joining it; §4.19),
  `inputActions.*` (get, setAction, removeAction, setMap, override, state, control; §4.22), `joints.*`
  (create from world positions, list with play-mode forces and angles; §4.9), `audio.*` (mixer, setBus,
  removeBus, setVolume; §4.10), `navigation.*` (bake, info, findPath; §4.23), `profiler.*` (start, stop,
  clear, setOptions, capture: stepped Play frames or live frames, getState, getSummary with the CPU-vs-GPU
  verdict, getScripts, getFrame, select, save, load; [`Design/Profiler.md`](Design/Profiler.md) §9) and the
  windowed editor's `editor.screenshot`, `editor.openWindow`, `editor.setLayout`, and `debug.*` (the Lua
  debugger: breakpoints, exception filters, continue/pause/step with `wait`, threads, stackTrace, scopes,
  variables, evaluate, setVariable, source, startAdapter/stopAdapter; `Design/LuaDebugger.md` §7). While
  the game is stopped in the debugger only `ReadOnly` and `DebuggerSafe` commands run; others answer
  `DebuggerStopped`. C# plugin editor
  commands are mirrored into the registry as `plugin.<plugin>.<action>` (`PluginCommandMirror`: schema
  validation, a whole-scene undo step, `PluginError`), following plugin loads and hot reloads.
- **JSON-RPC 2.0 over loopback TCP** (`Remote/RpcServer`): newline-delimited messages, each
  connection authenticates first with `session.authenticate {token}` (constant-time compare, 10 s
  timeout, not extended by trickled bytes, 64 KiB messages until then); 32 MiB message limit
  (`--max-message-mb`), nesting depth 64, 10,000 members per object, batches of 1,000 requests,
  8 connections, 256 queued requests per connection; reader and writer threads per connection, commands run on the main
  thread (`EditorRemote::Pump`). A single request still executing when the Lua debugger stops the game is
  answered at once with `DebuggerStopped` (`RpcServer::AnswerInFlight`); `debug.*` waits answer later
  through a `CommandAnswer` the server parks (`CommandOptions::DeferredAnswer`). The windowed editor's status bar can pause remote control: every
  request except `editor.info` then answers `Busy` (`data.reason`); `EditorRemote` keeps the last five
  command names (cut to 64 bytes) and a count for the status bar. Every serving editor holds `Library/EditorLock` and writes
  `Library/EditorSession.json` (`fileVersion`, `protocolVersion`, `pid`, `host`, `port`, `token`,
  `mode`, `project`, `editorVersion`, `startedAt`; owner-only permissions).
- **Editor command line**: `--project <dir>` or `--new-project <dir> [--template 3DStarter|3DPlatformer|Empty]
  [--name N]`, `--headless` (no window; `--no-gpu` skips the device), `--serve` (stay up and serve
  RPC; `--no-rpc` disables it), `--port N`, `--exec <batch.json> [--exec-output <file>]` (exit code
  0 when every step succeeded), `--idle-timeout S`, `--parent-pid P` (exit with the parent),
  `--dump-commands <file>`, `--dump-commands-md <file>`, and the engine's options (`--physics-threads N`).
  Exit codes: 0, 1 `--exec` failed, 2 usage, 3 project
  locked or not opened, 4 RPC server could not start, 70 internal error. Unsaved scenes go to `Library/Recovery` on every exit path.
- **CLI** `melaphyre` (`Melaphyre-Cli`, links `Melaphyre-EditorLib` for the protocol code):
  `call <method> [params]` (JSON, `key=value`, `@file`, `-`), `batch <file>`, `start`, `stop`,
  `status`, `log`, `screenshot`, `commands`, `describe`, `mcp`, `version`. It finds the project from
  the working directory or `--project`, connects through the session file and starts a headless
  editor when none runs (exits after 15 idle minutes). Exit codes: 0 ok, 1 command error, 2 usage,
  3 no editor, 4 timeout, 5 authentication, 6 protocol.
- **MCP** `melaphyre mcp` (stdio): every command is a tool `family_action` (plus `editor_status`,
  `editor_call`, and `project_open`/`project_create`, which start the headless editor for that
  project; it lives as long as the MCP session). Both protocol eras are served: the stateless
  2026-07-28 revision (`server/discover`, per-request `_meta` protocol version) and the
  `initialize` handshake of 2025-11-25, 2025-06-18, 2025-03-26 and 2024-11-05. Registered for Claude
  Code in the repository's `.mcp.json` through `Scripts/melaphyre.py` (finds the newest built CLI).
- Responses are JSON with explicit errors (`code`, `message`, `data.name`, usually `data.hint`).

### 4.16 Runtime and export (`Melaphyre-Runtime`, `Melaphyre-Editor/src/Export`)

- `Melaphyre-Runtime` loads `<exe dir>/Game/` (the single `.mproj`, `Assets.mpak` mounted in the
  `VirtualFileSystem` with `AssetRegistry.yaml` → `RuntimeAssetManager`, cooked artifacts and asset files,
  prebuilt plugins in `Game/Library/Plugins`), or with
  `--project <.mproj or folder>` a source project (editor asset mode, plugins built from source:
  development runs and the FeatureTest). It opens the window from `PlayerSettings` (title, size,
  fullscreen, resizable, VSync), loads `StartScene` (`--scene <path>` overrides it), starts it and
  renders it with a `SceneRenderer` (offscreen when headless, with graphics when a GPU exists). No
  editor code is linked; `--demo-scene` shows the renderer's demo scene without a game. The log goes
  to the console (not in Dist builds) and to `<user log directory>/<executable name>.log` (§4.1), or
  to `--log-file <path>`. `--version` prints the build identity as one JSON line
  (`{"product", "version", "commit", "dirty", "identity", "configuration"}`) and exits.
- `RuntimeLayer` implements every `ScriptEngine` host service: `Application.Quit(exitCode)` closes
  after the frame with that exit code (0–255), `Screen` reports the window size (screen coordinates,
  like `Input.mousePosition`; headless: the render size), cursor requests set the window's cursor
  mode, `Scene.Load` parses the scene inside the call (errors are raised in the script) and swaps
  scenes after the frame's update (old scene stopped, new one started), `Application.targetFrameRate`
  drives a `FrameLimiter` (`Platform::SleepUntil`), and `ResetHostRequests` runs at shutdown.
- `--lua-debug-port N` serves the Lua debugger's Debug Adapter Protocol on 127.0.0.1:N (VS Code attaches;
  off by default; 0 picks a free port, named in the log's attach line), `--lua-debug-wait` loads the start scene once a client has attached and configured.
  While the game is stopped the window answers its events (showing the last frame) and the adapter its
  requests; a client's `terminate` (or the window's close) ends the stopped scripts and quits
  (`Design/LuaDebugger.md` §3).
- Failures: errors logged by the engine (the `Core` logger: script faults, asset, physics, audio,
  plugin and graphics failures) and the player's own failures (start scene missing, ...) are counted.
  Messages games write themselves (`Debug.LogError`, C# `Log.Error`) are their own output. A run with
  failures exits with at least 1 (`Application.Quit`'s code otherwise); a game that cannot start
  exits 1, a bad command line 2. Layers may set the exit code in `OnDetach` (scenes stop there, so
  faults in `OnDestroy` count): `ApplicationMain` reads it after `DetachAllLayers()`.
- Profiling: `--profile <path> [--profile-frames N] [--profile-format capture|chrome]` writes a profiler
  capture of the game's first N frames (default 300; exported Dist games too;
  [`Design/Profiler.md`](Design/Profiler.md) §11).
- Automated runs: `--headless --frames N` runs N frames (export verification). `--verify-report
  <path>` writes, when the run ends, what it proved as JSON (`Engine/VerificationReport.h`, file
  version 1): `build` (as `--version`), `game`, `startScene { reference, loaded, name }`, `frames` run
  with a running scene, `requestedFrames`, `scriptFaults` (`ScriptEngine::GetFaultCount`),
  `engineErrors`, `runtimeFailures`, `validation { enabled, messages }`, `quit { requested, exitCode }`
  and `exitCode`; a report that cannot be written fails the run. `--test` gives every
  frame the project's fixed timestep (`ApplicationSpecification::FixedFrameTime`), seeds
  `math.random` with 1, isolates `Prefs` in a temporary file and runs until the game calls
  `Application.Quit(failures)`: exit code = reported failures + counted failures + 1 if the run ended
  without `Quit` (`--timeout-frames N`, default 36000, or a closed window), capped at 255.
  `--api-coverage` turns on `ScriptSettings::RecordApiCoverage` in every scene and adds one failure
  per Lua API member no script used. `--no-plugins` runs without the game's C# plugins (machines
  without .NET). `--physics-threads N` (every engine executable that calls
  `DeclareEngineCommandLineOptions`) sets the Jolt worker count (0 = main thread only).
- Dedicated servers: `--no-graphics` implies `--headless` and sets `EngineSpecification::Graphics =
  false`, so no GPU device exists even on a machine with one (the "Engine initialized" line says
  `graphics: disabled`, the runtime "no graphics"; a machine without a GPU says `off`); no scene
  renderer is made and nothing is rendered per frame. It cannot be combined with `--demo-scene` or
  `--vk-validation`. Lua APIs that need graphics behave as on a machine without a GPU. Frame pacing:
  `RuntimeSpecification::FrameRate` caps frames when no script sets `Application.targetFrameRate`
  (the script wins): `--frame-rate N` (0 = no cap, at most 1000), else `PlayerSettings::HeadlessFrameRate`
  in headless runs (default 60), else no cap (windowed runs are paced by VSync). Test runs ignore both
  the project setting and scripts' requests and are paced only by `--frame-rate` (networked tests need
  real time between frames); export verification passes `--frame-rate 0`. The scene's fixed steps
  (physics, `OnFixedUpdate`) keep the project's `FixedTimestep` at any frame rate: a frame runs as many
  steps as its time covers, at most `MaxFixedStepsPerFrame` (8), so a server slower than an eighth of
  the physics rate loses simulation time. GettingStarted.md "Dedicated servers" is the user guide.
- Network roles (§4.19): `--server`, `--host` or `--connect ADDRESS[:PORT]` start that role in every
  scene the run starts, right after `OnRuntimeStart` (port: `--port N`, else `Network.Port`; servers
  bind `Network.BindAddress`); a role that cannot start ends the run (a runtime failure). `--quit-on-disconnect`
  (with `--connect`) ends the run once the client's session ended: exit code 0 when the server closed
  it (`ServerShutdown`, `Disconnected`, `Kicked`), else 1. Invalid combinations exit 2.
- Export is the library `GameExporter::Export(project, ExportOptions) → Result<ExportReport>`
  (`Melaphyre-Editor/src/Export`, in `Melaphyre-EditorLib`); the `build.export` command
  (RemoteControl.md §5.14) uses `ExportJson` (parameter schema, `ParseOptions`, `Report`,
  `FailureData`, `VerificationData`) to map its parameters onto `ExportOptions` and its `ExportFailure`
  (`NotAllowed`, `IoError`, `BuildFailed`, `Cancelled`, with the step) and a failed
  `ExportReport::Verification` (`BuildVerificationFailed`) onto error codes. Steps: validate (the
  output folder must not be inside the project nor contain it or the engine build; it must be
  missing, empty or a previous export), prepare (write the `.melaphyre-export` marker first; `Clean`
  empties only marked folders), copy the runtime of the chosen configuration's build
  (`FindRuntimeDirectory`: `bin/<Configuration>/`) renamed to the game name (a safe file name) plus
  its shared libraries, `Resources/` without `Resources/Editor`, the project file into `Game/`, write
  `Game/Assets.mpak` (`Design/AssetPipeline.md` §5: the registry from the editor's open
  `EditorAssetManager`, else a scan of its own; `Cooked/<handle>.mpa` artifacts through
  `EditorAssetManager::CookAsset`; every file of the asset folder except `.meta` files and the sources
  of fully cooked files; zstd per entry, checksums, a table of contents), build every C# plugin
  (Release, intermediates in a temporary folder) into `Game/Library/Plugins/<Name>/` and copy
  `DotNet/` (ScriptCore, runtime config, deps) when there are plugins, then verify by running the
  game headless for `VerifyFrames` frames. Validation first refuses (BuildFailed, nothing written) a
  runtime whose build identity (`QueryRuntimeBuild`: `--version`) is not the editor's
  `GetBuildInfo().Identity`, naming both and `GetRebuildCommand` (`python Scripts/build.py --config
  <Config> --target Melaphyre-Runtime`); the marker records the identity. Verification
  (`--verify-report`, `--log-file` in a temporary folder) passes only with exit code 0 and a complete
  report: same identity and game, start scene loaded, every requested frame, no script faults, engine
  errors, runtime failures or validation messages; anything else is listed in
  `ExportVerification::Problems`, so a runtime that exits 0 without loading the game (or predates the
  option) fails. `RunGame` returns the game's printed output and, with `CaptureLog`, its log file
  (`GameRunResult::Log`): Dist games print nothing, so the log is the evidence `build.export` and
  `build.run` return.

### 4.17 Animation (`Melaphyre/Animation`)

Design: [`Design/Animation.md`](Design/Animation.md). Recipe: the `animation` skill.

- **Data** (Asset module, CPU only): `Skeleton` and `AnimationClip` are sub-assets of glTF models
  (§4.7); `AnimatorController` is a `.controller` YAML file (`AnimatorControllerSerializer`,
  `AnimatorControllerImporter`): parameters (Float, Int, Bool, Trigger), states (clip, speed, loop,
  optional speed parameter), a default state and transitions (from a state or any state, conditions,
  exit time, crossfade duration, offset). Loading normalizes it: invalid references are dropped with
  warnings; duplicate names fail.
- **Bones are entities** (the model's node hierarchy): attachments are parenting, scripts read and
  override bones in `OnLateUpdate`, copies remap `SkinnedMeshRenderer.Bones`.
- `AnimationSampler`: glTF sampling (step, linear with shortest-arc slerp, cubic spline);
  `AnimationMath` (nlerp blending, swing-twist yaw); `AnimatorStateMachine`: the controller logic
  without scenes (Unity semantics: any-state transitions first and also during crossfades, exit-time
  crossings per loop, triggers consumed by the transition that fires, interrupted crossfades blend from
  a frozen snapshot).
- `AnimationSystem` (`ISceneSystem` "Animation", `Order` 200, not in Simulate mode): binds each
  controller's clips to entities by name path from the Animator (falling back to a unique descendant
  name), keeps each bound entity's first pose as its rest pose, advances the machine by the scaled (or
  unscaled) frame time × `Speed`, blends up to two states, writes the animated properties of the bones
  (properties that stop being animated return to rest), and extracts root motion: the root node's
  horizontal motion and yaw in the Animator's space, pinned in the pose and applied through
  `PhysicsScene::MoveCharacter` or the transform (`RootMotion: Apply`), or reported (`Manual`).
  Missing controllers, clips and bones are warned once per Animator.
- Methods (`MethodInfo` on `Animator`, so Lua, C# and RPC share them): `Play`, `CrossFade`,
  `Set/Get{Float,Integer,Bool}`, `SetTrigger`, `ResetTrigger`, `GetCurrentState`, `GetNextState`,
  `IsInTransition`, `GetNormalizedTime`, `HasState`, `GetBone`, `Attach`, `GetDeltaPosition`,
  `GetDeltaRotation`. Edit mode does not run Animators (the editor previews poses, §4.14).

### 4.18 UI (`Melaphyre/UI`)

Design: [`Design/UI.md`](Design/UI.md); recipe: the `game-ui` skill; sample: `Projects/UIDemo`. The
module depends on Scene, Asset and Core only: the renderer draws what it resolves.

- **Spaces**: screen and canvas space have their origin at the top-left with +y down (like
  `Input.mousePosition`); anchors and pivots (0, 0) are top-left. A canvas lays its elements out in
  canvas units = screen pixels / scale factor (`RectLayout::ComputeScaleFactor`: constant, or scaled
  from the reference resolution by matching width/height logarithmically, expanding or shrinking).
- `RectLayout` (pure maths): Unity's RectTransform resolution, offsets, anchor/pivot changes that keep
  the rect, 2D affines (`UIAffine`: rotation and scale about the pivot, inherited), layout groups
  (`ArrangeLinear`, `ArrangeGrid`).
- `UILayout::Resolve(scene, screenSize)`: the active root canvases sorted by sort order then hierarchy,
  each subtree walked parents first (inactive entities and children without a RectTransform end a
  subtree), layout groups placing their children, masks intersecting clip rectangles. A pure function of
  the scene and the size, so every renderer, the event system and the editor agree.
- `UIGeometry` (image quads: simple, preserve aspect at the pivot, 9-sliced at one canvas unit per sprite
  pixel at 100 pixels per unit, linear and radial fills) and `UIDrawList` (commands in paint order and
  `ComputeBatchOrder`; selectables are tinted by the event system while playing, by their resting colour
  otherwise).
- `UIEventSystem` (device-independent, unit-tested with synthetic `UIInputFrame`s): hit testing (top
  canvas first, reverse paint order, inside masks and rotated rects; images with `RaycastTarget`,
  selectables, scroll rects), hover and press bubbling to the nearest selectable, clicks, a 10-pixel drag
  threshold (a drag of a scroll view under a button cancels its click), slider dragging in the handle's
  area, wheel scrolling, inertia and clamping, keyboard/gamepad navigation (arrows, D-pad, left stick;
  0.5 s repeat delay then 0.1 s; explicit neighbours or Unity's automatic search inside the focused
  element's canvas; nothing focused: the first move or submit focuses the top canvas's `FirstSelected`,
  else its first selectable), submit (click, toggle flip) and cancel, value tracking (one `ValueChanged`
  per change by any path, `WithoutNotify` setters) and colour transitions over `FadeDuration`.
- `UISystem` (`ISceneSystem` "UI", order −200: before scripts; not in Simulate) reads `Input` (unscaled
  time, so pause menus at time scale 0 work), resolves the layout at `UISystem::GetScreenSize()` (Engine
  wires `ScriptEngine::GetScreenSize`: the window in screen coordinates; the editor its Game view's size,
  in edit mode too), dispatches `UIEvent`s to `IUIEventHandler`s (a handler removed during a delivery
  never makes another miss the event) and advances transitions in `OnPostUpdate`. While the host's cursor
  is locked (`UISystem::IsPointerLocked`, Engine wires `Screen.cursorLockMode == "Locked"`) the pointer
  hovers and presses nothing; keys and gamepads still navigate. `GetCurrentLayout()` answers component
  methods from one layout until a scene notification, the event system or `InvalidateLayout` changes
  it. `UIFactory` builds the standard elements (Canvas, Panel, Image, Text, Button, Toggle, Slider,
  ScrollView) from built-in sprites.
- Hardening: `RectLayout::Sanitize` clamps anchors and pivots to ±`MaxAnchor` and positions, sizes,
  spacings and scales to ±`MaxCoordinate`; an element whose rect or transform still overflows is left out
  of the layout with its subtree, so nothing infinite reaches the GPU, `GetScreenRect` or `ui.layout`.
- Scripting: `ScriptUIBridge` (Scripting module, an `IUIEventHandler` the `ScriptSystem` installs while
  the scene runs with a UI system) sends each event to the element's behaviours as `On<Event>(value)`
  (`OnCancel` also to the ancestors), then to the `UI.AddListener` listeners, which are removed when they
  raise an error or their entity is destroyed. The `UI` namespace (`UIBindings.cpp`) covers focus, hover
  and the factories; `RegisterUIMethods` adds component methods (`RectTransform.GetScreenRect`,
  `ContainsScreenPoint`, `Canvas.GetScaleFactor`, `GetSize`, the `WithoutNotify` setters, `ScrollRect`
  positions) that Lua, C# and remote control reach through reflection. `Screen.fullScreen` is a
  `ScriptEngine` host service: the runtime switches its window, the editor and headless runs record it.

### 4.19 Networking (`Melaphyre/Networking`, `Platform/ENet`)

Design: [`Design/Networking.md`](Design/Networking.md) (wire format, limits, choices); recipe: the
`networking` skill; sample: `Projects/NetArena`. Server-authoritative multiplayer over UDP with ENet
1.3.18 (vendored; only `Platform/ENet/ENetTransport.cpp` includes it). Nothing needs a GPU or a window:
a dedicated server is `Melaphyre-Runtime --no-graphics --server`.

- **Layers**: `NetworkTransport` (connections, channel 0 reliable ordered, 1 snapshots and 2 user
  messages unreliable sequenced; `Poll`, `Flush`, `KeepAlive`; `CreateUdpTransport()`; tests use a
  `MemoryTransport`), the codec (`NetworkWriter`/`NetworkReader`: varints, finite floats, valid UTF-8; the
  reflection `Value` within depth, element and size limits; entities travel as network IDs, assets as
  handles), the protocol (one message per packet, nine types, disconnect reasons on the wire),
  `NetworkSession` (no scene: roles Server, Host and Client; the protocol version in ENet's connect data,
  then `Hello` with the game's name and version and `Welcome` with the peer ID; peer IDs count from 1 and
  are never reused, 0 is the server and a host's own client; a per-client token bucket of
  `MaxMessagesPerSecond`, a 5 s handshake deadline, both on real time) and `NetworkSystem` (an
  `ISceneSystem`, order −90, not in Simulate; `NetworkSystem::Get(scene)`).
- **Replication**: the server spawns prefabs whose root has a `NetworkIdentity` (prefab handle, owner,
  transform), binds the scene's own identities by entity UUID when it starts, sends a joining client the
  world and then `Ready` (the client destroys scene-placed identities the server did not bind), despawns
  what it destroys and changes owners. `NetworkTransform` snapshots (local position, rotation as
  4 × int16, scale, active state) go out at `SendRate` for entities that changed in the last three
  snapshots, the others about once a second, in packets of at most 1,100 bytes; clients show them
  `InterpolationDelay` behind a `NetworkClock` that follows the server's ticks, and their rigidbodies on
  replicated entities are kinematic. `DestroyWithOwner` despawns a leaving client's entities (otherwise
  the server takes them over).
- **Frame**: `OnBeginFrame` runs the ticks due (`TickRate` per second of unscaled time, at most 4 per
  frame) and dispatches the session's events to `INetworkEventHandler`s (scripts through the
  `ScriptNetworkBridge`, C# plugins through the `PluginNetworkBridge`); clients interpolate every frame;
  `OnPostUpdate` sends a due snapshot and flushes.
- **Messages**: `Network.Send`/`Broadcast` and `NetworkIdentity` `SendToServer`/`SendToClients`/`SendToOwner`
  carry a name and a `Value`, reliably or not; the server drops entity messages from non-owners (counted
  as `rejected`).
- **Security**: everything a peer sends is untrusted; malformed data disconnects that peer with
  `MalformedData` and a warning naming it, a client checks a server the same way. ENet's packet-size and
  waiting-data limits, `MaxClients` (+4 slots to answer "server full"), the handshake deadline and the
  message rate (whose burst covers a stall) bound memory and CPU; messages carry data, never code. IDs
  that wrap skip 0 and the live ones; replicated coordinates stay within ±10¹²; peer strings that reach
  the log have no control characters; a client dropped in the batch of its Hello is never announced, and
  sends to a peer that left in the same frame are dropped, not raised. Scripts that run in the middle
  (instantiation, activation, handlers) may end the session: a session generation stops stale work.
  Servers bind `Network.BindAddress`, 127.0.0.1 by default (`0.0.0.0` lets other machines join). No
  encryption or authentication (Roadmap, "Known gaps").
- **Sessions belong to their scene** and end with it (`ServerShutdown` for its clients). The runtime
  starts `--server`, `--host` or `--connect` in every scene (§4.16); the editor's `network.*` commands
  drive the play scene's session (§4.15), and a paused Play mode keeps it alive
  (`NetworkSystem::KeepAlive` from `EditorContext::Update`).
- **APIs**: Lua `Network` and the callbacks `OnPeerConnected`, `OnPeerDisconnected`, `OnNetworkMessage`
  (scene-wide, from any peer) and `OnNetworkEntityMessage` (the entity's own; owner-checked on the server)
  (ScriptingAPI.md "Multiplayer"); C# `Melaphyre.Network`, `NetworkIdentity` and the `Plugin` callbacks
  (interop version 2; §4.12, the `csharp-plugins` skill); the project's `Network` settings (§4.13).

### 4.20 Particles (`Melaphyre/Particles`)

Design: [`Design/Particles.md`](Design/Particles.md). The module depends on Core, Math, Reflection, Scene and
Asset (handles only); the renderer reads its simulations, scripting reaches it through reflection methods.

- `ParticleSimulation`: one emitter and its particles, independent of scenes (settings, world matrix,
  gravity and a step per call): structure-of-arrays storage that grows geometrically and never shrinks
  (no per-frame allocation once steady), stable removal (emission order is kept), emission by rate over
  time with exact birth times inside a step, rate over distance along the emitter's path, bursts
  (cycles, interval, probability), cycles and start delays, prewarm and `Simulate` (bounded work: what is
  gone before the end is passed over, the last two lifetimes run in 1/30 s steps, coarser for very large
  `MaxParticles`), shapes (`ParticleMath`: point, sphere, hemisphere, cone, box, circle, volume or
  surface, arc, axis +Y), gravity, drag, linear velocity, rotation, value noise (periodic along its scroll
  axis), and size and colour from 256-entry tables baked from the curve and the gradient (colours in
  sRGB, packed RGBA8 once per update). Every step's work is bounded: births that would already be dead
  are passed over without drawing, and a step tries at most 2 × `MaxParticles` + 1024 births and burst
  firings. A PCG32 stream (`Math/Random.h`) seeded from `Seed` (0: a hash of the entity's UUID) makes a
  run repeat for the same seed, calls and steps; settings are sanitized every call and sizes stay within
  [0, 100000], so no NaN or infinity reaches the particles.
- `ParticleSystemState` (an EnTT component, deliberately not reflected: never serialized, copied or
  undone) holds an entity's simulation, so the renderer finds play-mode particles and the editor's
  preview the same way and the particles die with their entity.
- `ParticleSceneSystem` (`ISceneSystem` "Particles", `Order` 300, also in Simulate mode): creates the
  simulations at start and when components are added, plays those with `PlayOnAwake`, simulates in
  `OnPostUpdate` (after the frame's last transform update) with the scaled or unscaled frame time ×
  `SimulationSpeed`, writes `ParticleCount`, stops and clears deactivated entities (reactivation replays
  on awake), reseeds when `Seed` changes and runs stop actions. Gravity comes from a provider the
  engine installs (`SetGravityProvider`): the running physics scene's, else the project's.
- Methods (`MethodInfo`s, so Lua, C# and remote control share them): `Play`, `Pause`, `Stop(Clear)`,
  `Restart`, `Clear`, `Emit(Count)`, `Simulate(Seconds)`, `IsPlaying`, `IsPaused`, `IsEmitting`,
  `IsAlive`; they need a playing scene.
- Rendering (`Renderer/ParticleRenderer`, one per SceneRenderer): `RenderScene` collects active systems
  (`ParticleItem`) and gives them an editor icon (`EditorIcon::Particles`, pickable); per view, emitters
  outside the frustum are culled by their bounds, and each visible emitter's particles become 48-byte
  instances (`ShaderInterop/Particles.h`: world position, size, world velocity, rotation, RGBA8 sRGB colour,
  the texture-sheet frame's UVs) in one structured buffer per frame, in emission order, reversed
  (`OldestInFront`) or back to front (alpha-blended `ByDistance`: a stable radix sort on view depth;
  additive systems are not sorted). One instanced draw per emitter (`Particles.hlsl`: camera-facing,
  stretched along the velocity, horizontal or vertical quads; straight alpha or additive; depth tested,
  not written; `Intensity` as an HDR multiplier) is merged into the transparent stage by the emitter's
  view depth. Texture sheet frames are the texture's grid sprites (`FindSheetFrames`, cached per
  texture and asset generation). Stats: `SceneRendererStats::Particles`. Without graphics nothing is
  drawn; the simulation runs anyway.
- Editor: `ParticlePreview` (Particles module, owned by the `EditorContext`) simulates the selected systems
  (and systems below them) plus those started by commands in edit mode, with the editor's frames, adding and
  removing only `ParticleSystemState` (the scene, its file, the dirty flag and the undo history never
  change); play mode and scene changes end it. The Inspector draws the component through the generic
  group/toggle/range/curve/gradient/record metadata plus Play/Pause, Restart and Stop; the Scene view
  outlines selected systems' shapes (`ParticleGizmos`) and shows a pickable icon. Commands
  `particles.play`, `pause`, `stop`, `restart` (`time`, `paused`: a deterministic moment for screenshots)
  and `state` act on the preview in edit mode and on the running systems in play mode, without undo;
  `entity.create` has a `ParticleSystem` preset ("Effects ▸ Particle System").

### 4.21 Materials (`Asset/Material`, `Asset/SurfaceShader`, `Renderer/ShaderCompiler`)

Design: [`Design/Materials.md`](Design/Materials.md). Materials are assets of the Asset module; their
surface shaders are compiled by the Renderer module's importer, which `Engine::Initialize` registers.

- `MaterialProperties` (`.mat` FileVersion 2): the PBR properties plus `ShadingModel` (Lit, Unlit),
  `VertexColor`, `Shader` (a `SurfaceShader` handle) and `Parameters` (untyped values by name, interpreted
  by the shader's declarations when used).
- `SurfaceShader` assets (`.hlsl` under `Assets/`): `SurfaceShaderSource` parses `#pragma property`
  declarations and refuses `#include`; the asset holds the properties, diagnostics (file and line) and one
  SPIR-V program per `SurfaceProgram` (forward Lit × alpha mode × diffuse model, forward Unlit × alpha
  mode, and per shading model the masked prepass with and without pick IDs and the masked shadow). A
  shader with errors still imports. Directives that read files (`#include` in every spelling,
  `__has_include`) are refused.
- `SurfaceShaderImporter` + `ShaderCompiler`: dxc (MP_DXC, the Vulkan SDK, the build's dxc, PATH) compiles
  the engine's scene shaders with `MP_CUSTOM_SURFACE=1` and the generated `UserSurface.hlsl` (property
  declarations and the user's code under `#line`), against engine sources embedded in the binary
  (`mp_add_shader_sources`). The result is cached in `Library/ShaderCache/<handle>.mpshader` under a key of
  the engine sources, the code and the jobs; `ImportContext::AllowCompilation` is false in exported games,
  which only read the cache that `build.export` packs into `Assets.mpak` (source and cache are read through
  `VirtualFileSystem`). Surface shaders stay out of the import cache and off the import workers.
- Renderer: one material binding layout (space 2: constants, five PBR maps, the surface parameters at b1,
  four surface textures at t5-t8); `GpuMaterial` selects the material's programs or the engine's
  permutations (`ForwardPBR` with `MP_SHADING_MODEL`); masked draws evaluate the surface in the prepass and
  shadow passes (full mesh varyings, frame constants, world matrix in the shadow push constants); missing
  or broken shaders draw magenta. Rebuilt shaders evict their pipelines and rebuild their materials.
- Editor and scripting: `MaterialJson` (fields + `Parameters`), the material and shader Inspector,
  `asset.create`/`asset.write`/`asset.info` shader results; Lua `Material` members and the
  `MeshRenderer` methods of `Scripting/MaterialMethods` (reflection, so C# too).

### 4.22 Input actions (`Melaphyre/Input`)

Design: [`Design/InputActions.md`](Design/InputActions.md). Named actions over Core's `InputState`, so
players can rebind controls and scripts work with keyboards and gamepads alike.

- `InputControl`: a control and its path (`Keyboard/W`, `Keyboard/Shift`, `Mouse/Delta`, `Gamepad/A`,
  `Gamepad/LeftStick`, `Gamepad/RightTrigger`); reads every connected gamepad, +Y up for sticks and mouse
  motion, triggers 0 to 1.
- `InputActionSettings` (the project's `Input` section; defaults: a "Player" map with Move, Look, Jump, Fire,
  Horizontal, Vertical): maps (`Enabled` at scene start) → actions (`Button`, `Value`, `Vector2`) → bindings
  (one path, or an `Axis`/`Vector2` composite of buttons; `Modifier`, `DeadZone`, `Scale`). One validating
  reader over `Value` trees serves the file, `project.setSettings` and the commands; errors name the map,
  action, binding and field.
- `InputActionSet`: compiled bindings with the player's overrides, per-frame values (largest magnitude
  wins, press point 0.5, taps between frames report both events), map flags, interactive rebinding (the
  next accepted control in a fixed order; cancel control; device filter; the action is suppressed until
  released). `InputActionSystem` (`ISceneSystem` "Input", order -300) owns one per running scene and updates
  it in `OnBeginFrame` from `Input::GetActiveState()`.
- `InputBindingOverrides`: the player's overrides, `Map/Action/slot` → path (and the slot's project control
  when it was rebound: a slot holding another control ignores it), shared by every scene, saved after each
  change to `<user data>/Prefs/<project>.input.yaml` (the editor: `Prefs/Editor/`) and reloaded when the project changes; bad entries are
  skipped, files that cannot be read or are newer are never overwritten, unparseable ones are kept as
  `.corrupt`; test runs of the player and the unit tests use temporary files.
- Lua `InputActions` (and `Input.GetAxis`), C# `Melaphyre.InputActions` (through `InvokeEngineJson`),
  Project Settings ▸ Input, `inputActions.*` commands.

### 4.23 Navigation (`Melaphyre/Navigation`)

Design: [`Design/Navigation.md`](Design/Navigation.md). Recast & Detour 1.6.0 (vendored, private to the
module; tests may include them for white-box checks).

- `NavMeshSurfaceComponent` bakes (`NavMeshBuilder`: collect static colliders or MeshRenderers without a
  Rigidbody, CharacterController or NavMeshAgent above them; Recast; one Detour tile) into `NavMeshData`, an
  asset (`AssetType::NavMesh`, `.navmesh` next to the scene, importer `NavMesh` reading through the VFS).
  `ValidateNavMeshTile` checks every count, size and index the way Detour reads them before Detour sees the
  data; malformed and truncated files are import errors.
- `NavigationSystem` (`ISceneSystem` "Navigation", order 100, not in Simulate): the scene's first baked
  surface as a `NavMeshQuery` (paths, surface raycasts, nearest points) and a `dtCrowd` of up to 256
  `NavMeshAgentComponent`s updated per frame in UUID order (deterministic), writing transforms, yaw and the
  runtime-only fields `HasPath`, `RemainingDistance`, `Velocity`, `Destination` (`IsStopped` pauses).
  `UpdatePosition` false hands movement to scripts (a CharacterController follows the agent's velocity).
- Agent methods `SetDestination`, `Stop`, `Warp` (reflection); Lua `NavMesh` (`FindPath`, `Raycast`,
  `SamplePosition`, `HasNavMesh`); C# `Melaphyre.NavMesh` (`InvokeEngineJson`); `navigation.*` commands
  (bake, info, findPath); the Inspector's Bake button; the Scene view's navigation overlay
  (`SceneRendererOptions::Navigation`, `Renderer::SetNavigationLineProvider`).

## 5. File formats

All text formats are YAML (UTF-8, LF, two-space indent), with PascalCase keys and a
`FileVersion`. Loaders read every older version and refuse newer ones with a message naming the
file; writers always write the current version, so saving upgrades a file. Examples:

```yaml
# Assets/Scenes/Main.scene
FileVersion: 2
Scene: Main
Entities:
  - Entity: 1795385630925148461
    EntityInfo: { Name: Main Camera, Tag: MainCamera, Layer: 0, Active: true }
    Relationship: { Parent: 0, Children: [] }
    Transform: { Translation: [0, 2, 8], Rotation: [-10, 0, 0], Scale: [1, 1, 1] }
    Camera: { Primary: true, Projection: Perspective, FieldOfView: 60, NearClip: 0.1, FarClip: 1000 }
  - Entity: 9012783456120934
    EntityInfo: { Name: Crate, Tag: Untagged, Layer: 0, Active: true }
    Relationship: { Parent: 0, Children: [] }
    Transform: { Translation: [0, 0.5, 0], Rotation: [0, 45, 0], Scale: [1, 1, 1] }
    MeshRenderer: { Mesh: Builtin/Cube, Materials: [Assets/Materials/Wood.mat] }
    BoxCollider: { Size: [1, 1, 1] }
    Rigidbody: { Mass: 10 }
    Script:
      Scripts:
        - { Script: !asset Assets/Scripts/Spin.lua, Enabled: true, Properties: { speed: 90 } }
EntityCount: 2
```

Values without a schema (script entries and their properties) mark references with tags: `!entity <id>`,
`!asset <handle>`, or `!asset <reference text>` in hand-written files.

Scene and prefab files (`.prefab`: `Prefab: <root name>` instead of `Scene:`, exactly one root
entity) end with `EntityCount`, the number of entries in `Entities`, written last. A file cut short at
any line has none, or a wrong one when cut inside the number: loading it fails with an error that names
the file, instead of loading the entities that were left as a smaller scene. `FileVersion: 2` requires
it. Version 1 files (written before it existed, or by hand with `FileVersion: 1`) need none: they load
unchecked, the file loaders say so once per file and run, and saving writes version 2. A version 1 file
that has an `EntityCount` is checked as well.

```yaml
# Assets/Materials/Wood.mat
FileVersion: 1
Material:
  BaseColor: [1, 1, 1, 1]  # sRGB rgb, linear alpha (every Color field is sRGB-encoded)
  BaseColorMap: Assets/Textures/wood_albedo.png
  BaseColorMapUVSet: 0     # 0 | 1 (every map has a UV set)
  Metallic: 0
  Roughness: 0.8
  MetallicRoughnessMap: 0
  MetallicRoughnessMapUVSet: 0
  NormalMap: Assets/Textures/wood_normal.png
  NormalMapUVSet: 0
  NormalScale: 1
  OcclusionMap: 0
  OcclusionMapUVSet: 0
  OcclusionStrength: 1
  Emissive: [0, 0, 0]
  EmissiveIntensity: 1
  EmissiveMap: 0
  EmissiveMapUVSet: 0
  AlphaMode: Opaque        # Opaque | Mask | Blend
  AlphaCutoff: 0.5
  DoubleSided: false
  Tiling: [1, 1]
  Offset: [0, 0]
  UVRotation: 0            # degrees (KHR_texture_transform: scale, then rotation, then offset)
```

```yaml
# Assets/Textures/wood_albedo.png.meta (written by the editor; Settings follow the importer's schema)
FileVersion: 1
Handle: 7345981230984512
Type: Texture2D
Importer:
  Name: Texture
  Version: 1
Settings:
  Usage: Color             # Color | Normal | Linear
  FlipGreen: false
  GenerateMipmaps: true
  Filter: Trilinear        # Point | Bilinear | Trilinear
  Anisotropy: 8
  WrapU: Repeat            # Repeat | Clamp | Mirror
  WrapV: Repeat
  MaxSize: 8192
  ReadWrite: false
SubAssets: []
```

Built-in assets are referenced by name (`Builtin/Cube`, `Builtin/DefaultMaterial`,
`Builtin/DefaultSky`, `Builtin/Inter`).

## 6. Testing

- `Melaphyre-Tests` (doctest), one folder per module; registered with CTest. Every bug fix
  gets a regression test. Tests never depend on test order or wall-clock timing.
- **GPU tests** (`GPU` test suite) share one headless Vulkan device with the validation layer
  (required), synchronization validation and NVRHI's validation wrapper; they **fail on any
  validation message**, including objects still alive when the device is destroyed. Without a
  Vulkan loader, driver or suitable device they are excluded and reported as skipped (never
  silently passed), even when the validation layer is missing as well; a GPU without the layer is
  a broken setup and fails; `MP_GPU_TESTS=require` turns
  skipping into failure. Runs whose filters exclude the suite never create a device. Window
  tests (`GPU-Window`) are opt-in (`--no-skip`, `Scripts/test.py --windowed`).
- **Lua API tests**: `Melaphyre-Tests/Lua/*.lua` run inside a scene through a small test
  harness; an API-coverage test fails when a bound function/property is untested.
- **Component coverage**: a test fails if a registered, non-hidden component does not appear in
  `Projects/FeatureTest/Assets/Scenes/FeatureTest.scene`.
- **FeatureTest project** (`Projects/FeatureTest`): every component in one scene, Lua suites run
  by an in-game harness (`Assets/Scripts/FeatureTest/Harness.lua`: describe/it/expect, tests run in
  a behaviour's coroutine and wait frames) that cover the whole scripting API, including real
  contacts and triggers, `Scene.Load` into a second scene and `Plugins.Call` into its C# plugin.
  `Melaphyre-Runtime --project Projects/FeatureTest/FeatureTest.mproj --test --headless
  --api-coverage` exits with the number of failures (suite "FeatureTest" of `Scripts/test.py` and
  CTest; with `--no-plugins` in builds without .NET), with or without a GPU. Melaphyre-Tests'
  `FeatureTest` suite exports it and runs the export the same way ("FeatureTest export").
- **Runtime and export tests**: the `Runtime` suite runs `Melaphyre-Runtime` as a process on small
  generated projects (exit codes, faults, test runs, `Scene.Load`, frame cap, start failures, usage
  errors, a server and a client as two processes); the `Export` suite checks `GameExporter` with a
  stand-in engine build and end to end with the real runtime. Melaphyre-Tests depends on
  Melaphyre-Runtime.
- **Network tests** (`Networking` suite): the codec against every malformed form, sessions over an
  in-memory transport (deterministic, explicit time), ENet over UDP and two running scenes on `127.0.0.1`
  (never `0.0.0.0`, which raises firewall prompts), stepped in bounded frame loops whose polls wait up to
  1 ms for a datagram; nothing sleeps. The `SampleGames` suite runs `Projects/NetArena`'s self-test as a
  dedicated server and a client on a reserved port ("Sample games").
- **Editor/command tests**: commands, undo/redo, prefabs, export, RPC server round trips,
  headless screenshot, CLI end-to-end.
- `Scripts/test.py` = build + unit tests + C# plugin tests + GPU tests + executable smoke tests
  (with Vulkan validation; a validation message fails them; the runtime runs `--demo-scene`) +
  FeatureTest + FeatureTest export + sample games (their self-tests, and the `SampleGames` suite) +
  format check.

## 7. Platform notes

- Windows: MSVC 2022/2026, Windows 10+. Linux: GCC 13+/Clang 17+, X11 and Wayland through
  GLFW. macOS: Apple Clang 15+, Vulkan via MoltenVK (portability enumeration + subset
  extension), `.app` packaging is future work.
- Tests run on Windows 11 (RTX 3090 Ti) and on Linux: Ubuntu 26.04 under WSL 2 with GCC 15 and
  Clang 21, where the GPU suites use Mesa's lavapipe (a software Vulkan 1.4 device that meets the
  device requirements) and a windowed run goes through WSLg. Hardware Vulkan drivers, audio devices
  and native desktop sessions on Linux are unverified (`Docs/Roadmap.md`, Known gaps).
- macOS builds and passes every test suite in CI (Apple Clang, Apple Silicon; `macos.yml`). The GPU
  suites skip there (no Vulkan device on the runners), so MoltenVK rendering and windowed runs on a
  Mac display are unverified. Portability still rests on construction: no OS headers outside
  `Platform/`, `std::filesystem` for paths, no MSVC-only extensions, one definition per name.
- Linux specifics: the Vulkan loader, PulseAudio/ALSA/JACK (miniaudio) and hostfxr are opened at
  run time, so the build needs no development packages for them; executables link statically against
  every vendored library and dynamically against glibc and libstdc++. .NET host packs are found
  under the portable (`linux-x64`) or the distribution's runtime identifier (`ubuntu.26.04-x64`).
