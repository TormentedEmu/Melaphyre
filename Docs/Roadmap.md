# Roadmap and status

Each phase ends with a review, a green `Scripts/test.py`, and a merge into `main` pushed to
`origin`. Status markers: ✅ done · 🔄 in progress · ⏳ planned.

| Phase | Scope | Status |
|-------|-------|--------|
| 0. Bootstrap | Repository + local remote, vendored dependencies, fonts, HDRIs, architecture, AGENTS.md | ✅ |
| 1. Foundation | CMake build (presets, Dist config, warnings), `Scripts/*.py`, Core (Application, Window, Events, Input with injection, Log + ring buffer, Assert, UUID, FileSystem, Platform services), Reflection (`Value`, registry), all component structs + registration, Scene/Entity (hierarchy, world transforms, systems, copy), YAML scene + prefab serialization, test infrastructure | ✅ |
| 2. Subsystems I | Vulkan device + swapchain + headless, shader pipeline, ImGui on NVRHI · Assets (meta files, registries, importers: textures, HDR, glTF, audio, fonts, scripts; built-ins) · Physics (Jolt) · Audio (miniaudio) · Lua core (state, behaviours, properties, math types, lifecycle) | ✅ |
| 3. Subsystems II | SceneRenderer (PBR, IBL, PCSS shadows, GTAO, bloom, tonemapping, FXAA, text, debug draw, editor overlays, picking, screenshots) · full Lua API + docs + coverage · C# plugins · command layer + JSON-RPC + CLI + MCP + headless batch · runtime + export | ✅ |
| 4. Editor | Unity-style editor UI on the command layer (hierarchy, inspector, project, console, scene/game views, gizmos, undo/redo, play mode, lighting, settings, build, Poly Haven browser) · FeatureTest project · end-to-end tests | ✅ |
| 5. Hardening | Cross-module review, portability audit (GCC/Clang/macOS by construction), performance pass, docs and skills complete | ✅ Windows, Linux and macOS pass every suite in CI (macOS without a GPU device) |
| 6. Acceptance | Build a complete sample game only through the AI-control tools; fix every gap found | ✅ Prismfall built through the AI-control tools alone; all ten gaps fixed |
| 7. Game UI | Sprites and a batched 2D renderer · canvases, rect layout, layout groups, images, text, buttons, toggles, sliders, scroll views · event system with keyboard and gamepad navigation · Lua API · editor (Inspector, ui.* commands, Scene view) · UIDemo sample | ✅ on `feature/ui` |
| 8. Networking | Dedicated servers (`--no-graphics`, headless frame rate) · ENet transport, wire protocol and Value codec · sessions (handshake, limits) · replication (spawns, scene entities, ownership, snapshots, interpolation) · Lua and C# APIs · `network.*` commands and runtime roles · NetArena sample | ✅ on `feature/networking` |
| 9. Particles | ParticleSystem component (emission with bursts, shapes, colour/size/velocity/rotation over lifetime, noise, texture sheets, four billboard modes, alpha and additive) · deterministic CPU simulation · instanced drawing in the transparent stage · edit-mode preview, Inspector sections, `particles.*` commands · Lua and C# · EffectsDemo sample | ✅ on `feature/particles` |
| 10. Materials | Lit and Unlit shading models · user HLSL surface shaders (`.hlsl` assets, `#pragma property` parameters) compiled by dxc at import into the forward, prepass and shadow permutations, cached in `Library/ShaderCache` and exported as SPIR-V · magenta fallback · hot reload · Inspector, create menu, `material.*`/`asset.*` · Lua and C# parameters · ShaderShowcase sample | ✅ on `feature/materials` |
| 11. Gameplay | Input actions (maps, composites, dead zones, modifiers, rebinding saved for the player) · physics joints · audio buses and mixing · navigation (Recast/Detour) · GameplayDemo sample | ✅ on `feature/gameplay` (awaiting merge) |
| 12. Instancing and LOD | Instanced drawing of repeated meshes in every pass (deterministic batching, per-instance data, the same image with instancing off) · render statistics in the editor, Lua and commands · the scene-side costs of many objects (world transform cache, cached hierarchy order) · LODGroup (levels by size on screen per view, LOD bias and maximum level in the project's Rendering settings and `Graphics`, ForceLOD, `_LOD<n>` model nodes, Inspector bar, LOD Levels shading, `lod.*` commands, Lua and C#) · InstancingDemo sample | ✅ on `feature/instancing` |
| 13. Lua debugger | Breakpoints (conditions, hit counts, logpoints, bound to code lines), pause and stepping across calls, tail calls, errors and coroutine waits, breaks on errors, threads, stacks with entities and behaviours, variables, evaluation and assignment · the stop loop (the game frozen mid-frame, the editor and the player responsive) · `debug.*` commands with waits answered at the next stop · the Debugger window · Debug Adapter Protocol server for VS Code (editor and `--lua-debug-port`) · `Debug.Break()` | ✅ on `feature/luadebugger` |
| 14. Profiler | Run-time profiler in every build (per-thread scope rings, frames that nest, history and captures, counters) replacing the Instrumentor · GPU pass timings (NVRHI timer queries per pass, read back without stalls) · script time per asset and entity · CPU-vs-GPU verdict · Profiler window (graph, hierarchy, timeline, GPU, counters, scripts) · `profiler.*` commands · capture files and Chrome export · `--profile` in the game player · Lua and C# markers | ✅ on `feature/profiler` |

## Log

- 2026-12-04 — Phase 0: repository created, dependencies vendored (see `Melaphyre/vendor/README.md`).
- 2026-12-05 — Design research for Phases 2–4 in `Docs/Design/` (RHI, scene renderer, assets, physics,
  audio, scripting, editor, remote control, C# plugins).
- 2026-12-05 — Phase 1: build system, Core, reflection, components, scene, serialization, prefabs and
  projects; 91 test cases green in Debug and Release.
- 2026-12-05 — Phase 2 RHI: Vulkan device on NVRHI (dynamic loader, validation sink, windowed
  swapchain, headless), shader pipeline (dxc → embedded SPIR-V tables), ImGui backend and layer,
  mip generator; GPU test suite with validation and synchronization validation.

- 2026-12-05 — Phase 2 Lua core (`feature/scripting`): sandboxed Lua state per running scene,
  behaviours with typed Properties and overrides, lifecycle, coroutines, the Phase 2/3 core API
  (math, Mathf, Time, Input, Debug, Scene, Entity, Transform, generic components and methods,
  Application, Prefs), the binding extension point, hot reload of definitions, generated LuaLS
  annotations and `Docs/ScriptingAPI.md`, and the Lua test harness with the API coverage test.

- 2026-12-05 — Phase 2: Vulkan device + ImGui, asset database and importers, Jolt physics, miniaudio audio and the Lua core merged and wired together (asset-backed clips, mesh colliders and scripts; physics contacts reach Lua callbacks); 386 unit and 21 GPU test cases green in Debug and Release.

- 2026-12-05 — Phase 3 Lua API completion (`feature/luaapi`): `Physics`, `Audio`, `Camera`, `Screen`,
  `Assets` and `Material` (with MeshRenderer material slots and per-renderer instances), `Scene.Load`,
  `Application.version/targetFrameRate`, `ScriptEngine` host services, `Scene::SetComponentField`
  with `OnComponentChanged`, and unscaled time that runs while the time scale is 0.
- 2026-12-05 — Phase 3 C# plugins (`feature/csharp`): .NET host (static nethost → hostfxr, versioned
  blittable interop tables), `Melaphyre.ScriptCore` (Plugin lifecycle, Log, Scene/Entity/ComponentProxy
  over reflection JSON, Input + Key, Time, Physics.Raycast, editor commands, script functions),
  collectible per-plugin load contexts with verified unload, `PluginManager` (discover, `dotnet build`,
  load, hot reload keeping the last good build), `PluginSystem`, the `PluginRegistry` for the command
  layer, Lua `Plugins.Call`/`Plugins.Has`, the plugin template, and the `Plugins` + `DotNet` test suites
  (the latter skipped without .NET).
- 2026-12-05 — Phase 3 SceneRenderer (`feature/renderer`): forward PBR with IBL, PCSS shadows (CSM,
  spot atlas, point cubes), GTAO, bloom, auto exposure, five tonemappers, FXAA, SDF text, debug lines,
  editor overlays, non-stalling picking and screenshots; GPU asset cache; the runtime and the editor's
  Scene window render through it.
- 2026-12-05 — Phase 3 command layer and AI control (`feature/remote`): `EditorContext` (project,
  scene, selection, dirty state, play state machine with exact restore, injected game input, recovery
  files), snapshot undo/redo with merging, `CommandRegistry` with JSON Schema validation and 104
  commands in 15 families (`Docs/EditorCommands.md`, generated), JSON-RPC 2.0 server on loopback TCP
  with token authentication and a project lock, headless editor modes (`--serve`, `--exec`,
  `--new-project`), the `melaphyre` CLI, the MCP stdio server (2026-07-28 and 2025/2024 revisions,
  `.mcp.json`), and the `editor-control` and `make-a-game` skills.

- 2026-12-05 — Phase 3 runtime (`feature/runtime`): `Melaphyre-Runtime` plays the exported game in
  `<exe dir>/Game` or a project given with `--project`: player settings (fullscreen, resizable, VSync),
  start scene or `--scene`, every scripting host service (quit with an exit code, screen size, cursor,
  deferred `Scene.Load`, frame limiter), headless `--frames` verification and `--test` runs (fixed frame
  time, failures as the exit code, `--timeout-frames`, `--api-coverage`); `Application.Quit(exitCode)`.
  Game export library (`GameExporter`: marker-guarded output folders, runtime + resources + project +
  assets + registry + plugins, headless verification; `ExportJson` for `build.export`). The
  `Projects/FeatureTest` project: every component in one scene, in-game Lua suites over the whole
  scripting API (606 members with `--api-coverage`), a C# test plugin, scene switching; run by
  `Scripts/test.py` and CTest directly and after an export.
- 2026-12-05 — Linux port (`feature/linux`): first build and test of the POSIX code on Linux (Ubuntu
  26.04, WSL 2). GCC 15 and Clang 21 build with warnings as errors; unit, C# plugin, GPU (lavapipe),
  smoke, FeatureTest and FeatureTest export suites pass in GCC Debug/Release and Clang Debug. Fixes:
  `fmt::join` needed `fmt/ranges.h`, NVRHI's static link order, ImGui's GLFW backend pulling in
  `<GL/gl.h>`, distribution-specific .NET host packs, `-Wmissing-field-initializers`; `MP_BUILD_ROOT`
  for build directories outside the checkout. macOS remains unverified.

- 2026-12-05 — Phase 5 engine hardening (`feature/hardening`): Known gaps audited against the code;
  `Project.Version` (`Application.version`, engine version as `Application.engineVersion`) and project
  `Scripting` limits feeding `ScriptSettings`; `Scene::IsInFixedUpdate` (`Time.inFixedTimeStep`, fixed-step
  `CharacterController.Move`); `--physics-threads`; scene notifications for activation and reparenting
  (`OnEntityActiveChanged`, `OnEntityParentChanged`, `Entity::SetActive`) so physics no longer polls the
  hierarchy, and indexed contact pairs; fixes for omitted optional component-method arguments, C# and Lua
  EntityInfo writes without change notifications, and an inverted-glyph-box allocation in font import
  found by the new AddressSanitizer build (`MP_ENABLE_ASAN`, `build.py`/`test.py --asan`: every suite
  passes under it on Windows); `test.py` green in Debug, Release and ASan (539 unit, 12 C#, 41 GPU test
  cases, smoke, FeatureTest and its export).

- 2026-12-06 — Linux with the native shader compiler: a clean clone of `main` (4917ee4) on the Linux
  file system, built with Microsoft's Linux dxc 1.10.2611 (`-DMP_DXC_EXECUTABLE=...`) and GCC 15,
  passes every `test.py` suite (unit, C#, GPU on lavapipe, smoke, FeatureTest, FeatureTest export,
  format).
- 2026-12-06 — Phase 4 editor UI (`feature/editor`): the command layer wired into play mode (screen
  size, cursor, `Scene.Load`), C# plugin commands mirrored into the registry, field writes notifying scene
  systems, `EditorViewportService` (Game/Scene screenshots, the Unity-style `EditorCamera`, framing,
  options, picking) in the windowed and the headless editor, `build.export`/`build.run`, and the
  windowed editor UI (`EditorUI`): Melaphyre Dark theme, fonts and DPI scale, per-project dock layout
  with presets, main menu, toolbar, status bar with remote activity, Hierarchy, Inspector (reflection
  field drawers, multi-edit, scripts, materials, import settings), Project browser with thumbnails,
  Console, Scene view (ImGuizmo gizmo, orientation gizmo, picking, marquee, asset drops, camera
  preview), Game view (aspects, input routing, cursor lock), Lighting, Project Settings, Preferences
  (shortcut rebinding), Undo History, Project Launcher, Poly Haven browser, Build window, ImGui file
  dialogs, notifications, `editor.screenshot`/`openWindow`/`setLayout`, and a headless UI test harness.
  Reviewed twice (four reviewers on the UI, three on the fixes); main's `Entity::SetActive`,
  `Project.Version`, `Scripting` limits and engine command-line options adopted; every `test.py` suite
  passes on Windows and the tree builds warning-free with GCC 15 and Clang 21.

- 2026-12-06 — Phase 6 acceptance: an agent built Prismfall (`Projects/Prismfall`, a falling-blocks
  game with HUD, sounds, self-test and a Dist export) using only the command layer and the user-facing
  docs, and reported ten gaps, fixed on `feature/gaps`: exports prove that they ran (a build identity of
  version, commit and changes digest that the runtime's `--version` must match, the game's
  `--verify-report` checked for start scene, frames, faults and errors, its `--log-file` log in
  `build.export`/`build.run`); the CLI creates and opens projects without `--project` (`melaphyre new`;
  `status` never starts an editor, as the help now says); offline audio follows the editor's play
  frames (`AudioGameClock`), so `play.wait` no longer piles up 256 unfinished one-shots; `lua.check`
  accepts `require` modules and reports behaviour or module; project files outside `Assets/` are listed,
  read and deleted, with `ProtectedPath`/`PathOutsideAssets` errors; the primary-camera lookup visits
  only cameras (Prismfall's `play.wait` 31 → 90 frames/s in a Debug editor); parameter names, screen-text
  anchoring and the `OnStart` play-test rule are documented. Prismfall's self-test runs in
  `Scripts/test.py` ("Sample games") and CTest; its export was verified end to end with the fixed
  `build.export` (and a stale runtime refused).

- 2026-12-06 — State of `main` (05f3ab9): every phase merged. `Scripts/test.py` passes all eight suites
  (unit, C# plugin, GPU, smoke, FeatureTest, FeatureTest export, Sample games, format) on Windows
  (MSVC, Debug: 666 unit, 13 C#, 45 GPU test cases) and on Linux (Ubuntu 26.04 in WSL, GCC 15, native
  dxc, GPU suites on lavapipe: 665 unit, the batch-file case being Windows-only). macOS remains
  unverified.

- 2026-12-06 — Polish after an independent review (`feature/polish`). Defects fixed, each with a
  regression test: utility windows (Lighting, Project Settings, Build, Undo History, Poly Haven,
  Preferences, Shortcuts) opened by command in a fresh layout all stacked at one spot, Project Settings
  too small to show anything and Undo History too narrow for its title; they now open at a default size
  per panel, cascaded from the centre so each title bar stays in view, keep a minimum size, and the
  layout ini remembers where the user moves them. Inspector vector fields cut values at the default
  width (-38.000 showed as "-38.00"); when the value column is too narrow, a vector's numbers now take a
  line of their own under the label, so -1234.567 shows whole. `melaphyre start --gui` no longer says it
  started a headless editor. Scene and prefab files end with an `EntityCount` (`FileVersion: 2`): a file
  cut short at a line end used to load as a smaller scene and is now an error naming the file;
  version 1 files (the sample projects' scenes among them, left as they are) still load, with one note
  per file. Added `LICENSE` (MIT), `THIRD-PARTY-NOTICES.md`, `Docs/GettingStarted.md`, a new README,
  GitHub Actions workflows for Linux (every push and pull request; GPU suites on lavapipe, ccache),
  Windows and macOS (by hand), `Docs/CI.md`, and `Scripts/build.py --keep-going`.
- 2026-12-06 — The GitHub repository (`origin`) becomes public; GitHub's standard hosted runners are
  free for public repositories, so the Windows and macOS workflows run weekly again (Mondays) besides
  by hand. `LICENSE` names the copyright holder, the README shows the Linux workflow's status, and
  the docs no longer name this machine's folders.
- 2026-12-06 — First Windows and macOS CI runs (`feature/ci-fixes`). Windows built and failed two
  suites, both fixed with regression tests: the GPU suite failed instead of skipping, because the
  runner has a Vulkan loader but neither a driver nor the validation layer and the layer is checked
  first (the environment now retries without validation before calling it a broken setup); and
  `Application.targetFrameRate`'s test bound needed a slow first frame, which only graphics give
  (the limiter guarantees nine periods before frame eleven, not ten). macOS compiled 609 of 727
  build steps and stopped at three errors, fixed: floating-point `std::from_chars` is unavailable
  before macOS 26 (the engine targets 13.0), so float text is parsed with the vendored fast_float
  v8.3.3 everywhere (a characterization test pins the rules), and an XDG helper unused on macOS.
  Windows now runs on every push and pull request (11 minutes); macOS stays weekly and by hand.
- 2026-12-06 — Skeletal animation (`feature/animation`; `Docs/Design/Animation.md`), no longer a 1.0
  non-goal. glTF skins and animations import as skeletons, skinned meshes (four joints per vertex) and
  clips (Step, Linear, CubicSpline), with `ImportSkins`, `ImportAnimations` and `RootMotionNode` settings;
  malformed skins and channels are import errors naming them. Animator controllers (`.controller`):
  Float/Int/Bool/Trigger parameters, states (clip, speed, loop), transitions with conditions, exit time,
  crossfades and any-state sources. The `Animator` component and the `Animation` scene system: bones
  are entities (attachments are children), crossfades from frozen snapshots, write defaults, root motion
  (Off, Apply onto the entity or its CharacterController, Manual for scripts). GPU skinning by compute
  pre-skinning per SceneRenderer, so every pass (depth, shadows of all light types, colour, picking,
  outlines) draws skinned instances unchanged, culled by posed joint bounds. Lua `Animator` methods
  and `Tween` (Penner easings for numbers, vectors, colours and rotations), a typed C# `Animator`; the
  editor's `animation.*` commands, Inspector sections, edit-mode preview and bone gizmos.
  `Projects/AnimationDemo` (Quaternius' Universal Animation Library, CC0): a third-person character
  with crossfades, root motion, a jump, a sword in its hand and a self-test in the sample games suite.

- 2026-12-06 — 2D sprites (`feature/ui`, Docs/Design/UI.md): `Sprite` assets as texture sub-assets
  (`SpriteMode` Single or Grid sheets with pixels per unit, pivot and 9-slice border), generated built-in
  sprites (`Builtin/Square`, `RoundedRect`, `Circle`, `Checkmark`), the `SpriteRenderer` component (tint,
  flips, simple or sliced, sorting layer and order) and `Renderer2D`, which draws sprites after the
  transparent pass sorted by layer, order and depth and batched by texture: 10,000 sprites of four textures
  take four draw calls and 7 ms per whole frame in Release (92 ms when every sprite needs its own draw).

- 2026-12-06 — Canvases and rect layout (`feature/ui`): the UI module (`Melaphyre/UI`) with `Canvas`
  (reference resolution, constant or scaled with the screen by width/height matching, sort order),
  `RectTransform` (anchors, pivot, position, size, rotation, scale; y down), `Image` (sprite, texture or
  solid; simple, sliced, filled linear and radial), `RectMask`, horizontal/vertical/grid layout groups
  with `LayoutElement` sizes, and UI text: a `TextRenderer` with a `RectTransform` lays out in its rect with
  horizontal and vertical alignment and word wrap (`TextLayout::MaxWidth`). `Renderer2D` draws canvases in
  one batch-ordered pass; the Game view lays them out at its resolution in edit mode too, which fixes the
  review's "screen UI only lines up while a script runs" for UI built on canvases.

- 2026-12-06 — UI elements and events (`feature/ui`): `Button`, `Toggle`, `Slider` (driven fill and
  handle) and `ScrollRect` with shared selectable settings (state colours with fades, explicit or automatic
  navigation), the device-independent `UIEventSystem` (hit testing in canvas space, hover, press, click,
  drag threshold, slider drags, wheel scrolling with inertia, keyboard and gamepad focus navigation with
  repeat, submit, cancel, value tracking) and the `UISystem` scene system that feeds it from `Input` on
  unscaled time and hands events to handlers; `UIFactory` builds standard elements from built-in sprites.

- 2026-12-06 — UI scripting (`feature/ui`): behaviours receive their element's events (`OnClick`,
  `OnValueChanged(value)`, `OnSelect`, `OnCancel` bubbling to ancestors, ...), the `UI` namespace (focus,
  hover, `IsPointerOverUI`, `AddListener`/`RemoveListener`, factories for the standard elements), UI
  component methods through reflection (screen rectangles, canvas scale and size, `WithoutNotify` setters,
  scroll positions) and `Screen.fullScreen`; Lua tests, C++ reflection tests and FeatureTest coverage.

- 2026-12-06 — UI in the editor (`feature/ui`): the Inspector's RectTransform card (Unity's anchor preset
  grid with Shift/Alt, position and size or edge distances per axis, anchors and pivot that keep the
  rect), `ui.create`, `ui.setAnchors`, `ui.setRect` and `ui.layout`, an `entity.create` Sprite preset,
  "2D Object" and "UI" create menus, and the Scene view drawing canvases at the Game view's resolution
  with their outlines and a 2D mode; command, model and UI harness tests.

- 2026-12-06 — UI sample (`feature/ui`): `Projects/UIDemo`, built with the editor's commands: a main
  menu (Play, Settings, Quit) and settings (master volume slider, fullscreen toggle, kept with `Prefs`)
  navigable with the keyboard and gamepads, a HUD with images and a health bar, a pause menu on unscaled
  time, a sprite world and a tiny 2D sprite scene; its self-test (30 checks, layout included) runs in
  `Scripts/test.py` "Sample games" and CTest; screenshots at 1280 x 720, 3840 x 2160 and 4:3. The
  standard elements' focus colour is now clearly brighter than their resting colour (gamepad players).
- 2026-12-07 — The macOS unit tests' hang (`feature/base64-odr`): lldb on the CI runner showed the
  Base64 test's `Result<std::vector<uint8_t>>` holding a corrupt vector. The editor had its own
  `Melaphyre::Base64` whose `Decode` returned a `std::string`; libc++ mangles both `Decode`s to one
  symbol (MSVC and libstdc++ do not), so on macOS the linker kept the editor's and the engine's
  callers (the Base64 test, glTF data URIs in the editor) read a string as a vector. One `Base64`
  now lives in `Core` (with the editor's `Encode`), and `Scripts/check_symbols.py` fails Linux CI on
  any name defined twice in the libraries (it finds the old duplicate and nothing else; macOS nm
  prints weak definitions as T, so it runs on Linux only).
- 2026-12-07 — macOS passes every suite in CI (`macos.yml`, Apple Clang, Apple Silicon): after the
  Base64 ODR fix, a missing Vulkan loader is no longer an error when headless (`VulkanLoader::Load`
  returns the reason; macOS runners have no loader), and the UI test harness turns off ImGui's
  macOS conventions so injected Ctrl means Ctrl (six editor tests). 782 unit tests, C#, smoke,
  FeatureTest, export and the sample games pass; the GPU suites skip (no device). macOS now runs on
  every push and pull request like Linux and Windows, and its diagnostic steps are gone.

- 2026-12-06 — Dedicated-server flags (`feature/networking`): `Melaphyre-Runtime --no-graphics` (and
  exported games) never create a GPU device, even on a machine with one, and render nothing (it implies
  `--headless`; the log says `graphics: disabled`); headless runs are paced by the project's
  `Player.HeadlessFrameRate` (default 60, 0 = as fast as possible, Project Settings ▸ Player) unless a
  script sets `Application.targetFrameRate`, and `--frame-rate N` overrides it (test runs: only
  `--frame-rate` paces them; export verification runs uncapped).
- 2026-12-07 — Networking core (`feature/networking`): design in `Docs/Design/Networking.md`; ENet
  1.3.18 vendored behind `NetworkTransport` (its sources reviewed for this design); a varint codec for
  the reflection `Value` with depth, element and size limits; nine protocol messages; `NetworkSession`
  (roles, handshake with protocol, game name and version, peer IDs, per-client message rate, handshake
  deadline, host-local delivery, graceful shutdown with reasons) and the project's `Network` settings.
  Every malformed form (truncation at every byte, bad tags, overlong varints, non-finite floats, invalid
  UTF-8) disconnects the sender with a logged reason, never asserts.
- 2026-12-07 — Replication (`feature/networking`): `NetworkIdentity` and `NetworkTransform`, the
  `NetworkSystem` (spawns, scene-placed entities bound by UUID, a world-then-`Ready` join, despawns,
  ownership checked on the server, owners' entities destroyed or taken over when they leave, snapshots
  of changed transforms split under one MTU, clients interpolating 0.1 s behind a clock that follows the
  server), the Lua `Network` namespace with three callbacks, the C# `Melaphyre.Network` (interop
  version 2), and FeatureTest coverage.
- 2026-12-07 — Multiplayer tools (`feature/networking`): `network.status/start/connect/disconnect` and
  `network.launchClient` (a headless client process joining Play mode); `Melaphyre-Runtime --server`,
  `--host`, `--connect ADDRESS[:PORT]`, `--port`, `--quit-on-disconnect`; a paused Play mode keeps its
  session (the editor answers the peers; found while play-testing the sample, whose client timed out
  between two commands), and session limits run on real time, so `play.wait` racing ahead cannot expire
  the handshake deadline of a process that is still connecting.
  `Projects/NetArena`, built with the editor's commands: players race for coins on a dedicated server or
  a player's host; its self-test runs a server and a client as two processes ("Sample games").
- 2026-12-07 — Networking security review (`feature/networking`): entity messages reach a new callback,
  `OnNetworkEntityMessage`, so a client's scene-wide `Network.Send` can no longer pass for an owner's (it
  moved every NetArena player); a client dropped in the batch of its Hello is never announced, and sends
  to a peer that left in the same frame are dropped (both faulted game scripts for good); scripts that end
  the session during a spawn or an activation no longer crash it; peer IDs, network IDs and connection
  handles wrap past 0 and live IDs, ticks are 64-bit; rate limits cover stalls; clients refuse coordinates
  beyond ±10¹² and servers never send non-finite ones; Hello strings with control characters are
  malformed; large unreliable messages travel as unreliable fragments; `network.launchClient` validates its
  address and port; `Network.BindAddress` defaults to 127.0.0.1. Each fix has a regression test.

- 2026-12-07 — Particles (`feature/particles`, `Docs/Design/Particles.md`): the `ParticleSystem` component
  through reflection (main settings with random ranges, emission by rate, distance and bursts, point, sphere,
  hemisphere, cone, box and circle shapes from the volume or surface, velocity with drag, colour gradient, size
  curve, rotation, noise, texture sheets from sprite grids, billboard, stretched, horizontal and vertical
  rendering, alpha and additive with an HDR intensity, stop actions); a structure-of-arrays CPU simulation that
  repeats exactly for a seed (PCG32), with exact birth times, prewarm and `Simulate`; the "Particles" scene
  system; one instanced draw per emitter merged with the transparent meshes back to front (stable radix sort
  per view); reusable `Curve` and `Gradient` types and reflection metadata for inspector sections, toggles,
  random ranges, curves, gradients and record lists; an edit-mode preview that never touches the scene or its
  history, a shape gizmo and a pickable icon; `particles.*` commands; Lua methods and fields, the C#
  `ParticleSystem` wrapper; the `Projects/EffectsDemo` sample with a self-test. Release, one thread: 100,000
  live particles update in 2.5 ms and render (sorted) in 5.9 ms of CPU time per frame; `Simulate` and
  prewarm do bounded work (0.2 s for 100 s of that system).
- 2026-12-07 — Materials (`feature/materials`, `Docs/Design/Materials.md`): materials get a shading model
  (Lit, Unlit) and an optional surface shader, a `.hlsl` project asset whose `void Surface(SurfaceInput,
  inout SurfaceOutput)` edits the surface the engine fills from the material, with `#pragma property`
  parameters (floats, vectors, colours, textures). The engine's forward, prepass and shadow shaders are the
  templates (`Include/Surface.hlsli`); the editor compiles 15 pixel programs per shader with dxc at import
  (`ShaderCompiler`, against engine sources embedded in the binary), caches them in
  `Library/ShaderCache/<handle>.mpshader`, reports errors with file and line, and recompiles on save (hot
  reload updates materials in place); broken shaders draw magenta. Masked surfaces cut the shadow and depth
  passes too. Inspector rows, "Unlit Material" and "Surface Shader" create items, `material.*` and
  `asset.*` support, Lua `Material` members and `MeshRenderer` reflection methods (C#), export of the
  compiled shaders (games never compile), FeatureTest coverage and the `Projects/ShaderShowcase` sample.

- 2026-12-07 — Input actions (`feature/gameplay`, `Docs/Design/InputActions.md`): the project's `Input` section
  holds action maps of Button, Value and Vector2 actions bound to keys (and either Shift/Control/Alt/Super),
  mouse buttons and motion, gamepad buttons, axes, triggers and sticks, with Axis and Vector2 composites,
  dead zones, scales and modifier buttons, validated with errors naming map, action, binding and field. Each
  running scene evaluates them at the start of every frame (largest magnitude wins, taps between frames
  report both events, maps enabled per scene). Players rebind slots interactively (the next accepted control,
  a cancel control, device filters) or by path; overrides are saved for the player in the user data
  directory and loaded at start. `Input.GetAxis` reads the Value actions ("Horizontal"/"Vertical" are
  defaults). Lua `InputActions`, C# `Melaphyre.InputActions` through a new generic interop entry
  (`InvokeEngineJson`, interop version 3), Project Settings ▸ Input, seven `inputActions.*` commands, and
  FeatureTest coverage.

- 2026-12-07 — Physics joints (`feature/gameplay`, `Docs/Design/Joints.md`): `FixedJoint`, `HingeJoint`
  (limits, velocity motor, position spring, friction), `SliderJoint` (limits, motor, friction),
  `DistanceJoint` (min/max range, soft spring), `PointJoint` and `SwingTwistJoint` (cone and twist limits)
  components as Jolt constraints between their entity's rigidbody and `ConnectedBody` or the world.
  Constraints follow body rebuilds, activation and destroyed entities without ever holding a removed body;
  limits, motors and springs change in place. `BreakForce`/`BreakTorque` end a joint with Lua
  `OnJointBreak(info)` and C# `Plugin.OnJointBreak` (a generic `OnEngineEvent` interop entry), then remove
  its component. `EnableCollision`, reflection methods (`IsConnected`, `GetForce`, `GetTorque`,
  `GetAngle`, `GetPosition`, `GetDistance`), joint gizmos, `joints.create`/`joints.list`, and FeatureTest
  coverage. Deterministic with any worker count.

- 2026-12-07 — Audio buses and mixing (`feature/gameplay`, `Docs/Design/AudioMixer.md`): the project's
  `Audio` section holds buses (Master with Music, Effects, Voice and UI by default) with a parent, a
  volume in decibels, mute, solo and low-pass, high-pass and delay effects (miniaudio's nodes), built as
  a node graph between the scenes' voices and the endpoint. `AudioSource.OutputBus` and a bus argument
  on `Audio.PlayOneShot`/`PlayClipAtPoint` route sounds; runtime volumes with fades, mutes, solos and
  effect parameters from Lua `AudioMixer`, C# `Melaphyre.AudioMixer` and `audio.*` commands; Project
  Settings ▸ Audio; offline tests (-6 dB halves, mute silences, parents scale children, filters cut
  high or low frequencies, the delay echoes) and FeatureTest coverage.

- 2026-12-07 — Navigation (`feature/gameplay`, `Docs/Design/Navigation.md`): Recast & Detour 1.6.0 vendored.
  `NavMeshSurface` bakes static colliders or meshes for an agent size into a `.navmesh` asset next to the
  scene (`navigation.bake`, the Inspector's Bake button), validated byte by byte before Detour reads it and
  loaded through the VFS in exported games. `NavMeshAgent` walks with Detour's crowd (speed, acceleration,
  angular speed, stopping distance, avoidance, `UpdatePosition` for CharacterControllers) with
  `SetDestination`, `Stop`, `Warp` and runtime `hasPath`, `remainingDistance`, `isStopped`, `velocity`; Lua
  `NavMesh.FindPath/Raycast/SamplePosition`, C# `Melaphyre.NavMesh`, `navigation.*` commands, the Scene
  view's navmesh and path overlay, and FeatureTest coverage on a baked asset.

- 2026-12-07 — GameplayDemo (`Projects/GameplayDemo`, built with the editor's commands): an arena with a
  hunter that chases the player along the navmesh while it sees them, a patroller, a door on a motor-driven
  hinge, a swinging chain of point joints, a pause menu whose sliders set the Music and Effects buses, and
  input actions with a rebindable Jump; its self-test runs in "Sample games" and CTest.

- 2026-12-07 — Instancing, stage 1 (`feature/instancing`, `Docs/Design/Instancing.md`): every mesh draw of
  every pass (shadows, depth, forward, transparent, selection outline, wireframe) is an instanced draw over
  per-frame instance buffers (world matrix rows, pick ID, flags; an instance index list per pass and shadow
  view). `InstanceBatcher` groups visible items that share a mesh, submesh, material (where the pass binds
  it) and pipeline state, by generation keys with a stable radix sort; blended items share a draw only with
  their back-to-front neighbours (and never across a particle batch). Surface shaders keep their contract
  (`ObjectOrigin` per instance). `Graphics.instancing` turns batching off with the same image (pixel-exact
  GPU tests); `SceneRendererStats` gains batches, instances and per-instance triangles, published for the
  game (`Graphics.stats`, `view.getStats`, the Game view overlay). Profiling showed the scene walks cost
  more than the draws: world transforms are now kept for unchanged entities, the hierarchy order is cached
  and checked instead of looked up per child, the walks fetch EnTT storages once, the entity map is a flat
  `dense_map`, and extraction remembers its last mesh and material. Release, 1920 × 1080, shadows on:
  10,000 static cubes from 11.1 to 3.2 ms per frame (90 to 311 fps, 3.4×), 50,000 from 57.4 to 15.0 ms (17
  to 67 fps, 3.8×); with instancing off the same build takes 8.4 and 35.4 ms.

- 2026-12-07 — LOD, stage 2 (`feature/instancing`, `Docs/Design/Instancing.md` §5): the `LODGroup` component
  (Unity's model: levels of renderer entities with screen-relative height thresholds, the culled range below
  the last, `LocalReferencePoint` and `Size`, `ForceLOD`). Every view picks each group's level from its own
  camera during extraction (deterministic: no time or hysteresis) and skips the other levels' renderers in
  every pass, so shadows, picking and the outline follow the level drawn; levels of many groups batch as
  instances. Quality settings `LODBias` and `MaximumLODLevel` join `Instancing` in `RenderSettings`, start
  from the project's new `Rendering` settings section (Project Settings window, `project.setSettings`) and
  change at run time through `Graphics.lodBias` / `Graphics.maximumLODLevel`; play mode's changes end with
  it. glTF and FBX models whose nodes are named `<name>_LOD<n>` instantiate with LOD groups (bounds from the
  meshes). Editor: an Inspector bar with the level the main camera shows and Recalculate Bounds, the Scene
  view's "LOD Levels" shading, `lod.setup` / `lod.recalculateBounds` / `lod.state`; Lua `GetCurrentLOD`,
  `RecalculateBounds`, statistics `lodGroups` / `lodHidden`; C# `LODGroup`.

- 2026-12-07 — Instancing and LOD, stage 3 (`feature/instancing`): the `Projects/InstancingDemo` sample, made
  with the editor's batch commands: a field of thousands of trees and rocks (prefabs of generated glTF models
  with `_LOD0`–`_LOD2` nodes), a flying camera, the frame rate and `Graphics.stats` on screen, I to switch
  instancing and B to cycle the LOD bias, a self-test in the "Sample games" suite and CTest, and a benchmark
  scene. Review fixes: binding sets after a failed buffer growth, the storage buffer limit, more than eight
  `_LOD<n>` nodes, hidden skinned renderers keeping their buffers.

- 2026-12-07 — LOD review round (`feature/instancing`): nested groups (a `_LOD<n>` node inside another
  group's level is listed as a nested group and culled while that level is hidden; a renderer two unrelated
  groups list draws only while both show it); the selection's CPU cost cut (flat arrays rebuilt only when a
  change touches them: the scene's new change log of created and destroyed entities, LOD-group and parent
  versions, a group's `LevelsVersion`; selection during the hierarchy walk, stamped
  marks, hidden renderers leaving the walk early); the demo's levels end at Unity's 1 % culled range.
  Release, 1920 × 1080, the demo's field: 10,000 objects 7.95 ms with LOD and 7.84 ms without (12× fewer
  triangles), 50,000 objects 31.9 against 38.8 ms; without instancing 12.7 / 13.4 and 40.6 / 54.1 ms
  (Instancing.md §7). Also: the SV_InstanceID rule corrected, the instance-limit error logged once, docs.
  Then entity creation and destruction stopped rebuilding the groups (a scene change log, components looked
  up by handle): spawning one entity per frame next to 50,000 groups went from 71.8 to 47.5 ms (54.1 without
  LOD).

- 2026-12-08 — Lua debugger (`feature/luadebugger`, `Docs/Design/LuaDebugger.md`): one hook dispatcher shared
  with the instruction budget; line breakpoints bound to the next code line (conditions, hit counts,
  logpoints), pause, step in/over/out across calls, tail calls, errors and coroutine waits; breaks on
  uncaught or all errors; threads, stacks naming the entity and behaviour, scopes, variables with stable
  references, evaluation and assignment on an isolated thread under its own budget; `Debug.Break()`. The
  game stops inside the hook in a nested stop loop: frozen mid-frame (engine calls into scripts refused,
  imports held, network kept alive) while the editor keeps drawing and answering; Stop Play, window close
  and quit while stopped end the stopped scripts without running another line. `debug.*` commands with
  waits answered at the next stop and early `DebuggerStopped` answers for requests caught by a stop, the
  Debugger window (source with gutter, call stack, variables, watches, breakpoints, F5/F6/F9/F10/F11), and a
  Debug Adapter Protocol server for VS Code in the editor (Preferences, `debug.startAdapter`) and the game
  player (`--lua-debug-port`, `--lua-debug-wait`). Cost on a script-heavy scene (200 behaviours, ~30 000 Lua
  lines a frame): without a session 0.65 ms per frame in Release (4.98 in Debug), with a session and no
  breakpoints 0.62 (4.86) — the same hook mask, so no overhead — and 1.26–1.41 ms (46–47) with a breakpoint
  set (Lua's per-line trap). A review round fixed the budget of engine calls made by evaluations, coroutines
  freed during a stop, a kept `_ENV` proxy, paging of big tables, a reentrant adapter pump and an abort that
  let one more instruction run.

- 2026-12-08 — Profiler (`feature/profiler`, review item 10; `Docs/Design/Profiler.md`): the Instrumentor and
  its `MP_ENABLE_PROFILING` sessions replaced by a profiler in every build, switched at run time: per-thread
  rings of begin/end records drained into frames (frames nest, so a stepped capture is frames of its own), a 300-frame history and captures of N frames, counters, script time per script asset
  and entity (scopes around the call sites, no Lua hook), Lua and C# markers; GPU pass timings from NVRHI
  timer queries around every pass, read back without stalls and delivered to the frame that recorded them;
  analysis with a CPU-vs-GPU verdict; capture files (JSON, zstd above 1 MiB) and Chrome traces; the
  Profiler window (graph, hierarchy, timeline, GPU, counters, scripts), `profiler.*` commands and the game
  player's `--profile`. Release, the InstancingDemo benchmark (CPU-bound): off 7.91 ms against 8.04 ms
  before the profiler (noise), recording +0.6 to +2.3 %, capturing within noise; with 2,000 scripted
  entities (2,133 scopes a frame) recording +2.8 to +4.8 %, capturing +2.4 to +3.7 % (two measurements).
  A second review: captures the engine writes are always loadable (one validation for reader and writer),
  analysis memory follows the samples, C# markers allocate nothing.

- 2026-12-09 — Asset drops and first-use fixes (`feature/asset-drops`; `Docs/Design/Editor.md` §13.3, §14.1,
  §25.5), from a person's first session with the windowed editor on a project of their own (an FBX character,
  a platform, one material). Reported: a material dragged onto an object in the Scene view did nothing (the
  Inspector's colour picker was still open, and an open ImGui popup spends the press that starts the drag on
  closing itself; the picker now lets it through), and animator controllers could not be made or added (the
  Create menus offer them, Add Component shows what is already there). Built around them: one drop model for
  the Hierarchy and the Scene view (materials per slot with a preview, also on skinned meshes, controllers,
  clips, audio clips, scripts, several assets as one undo entry, a label by the cursor) and submesh picking.
  Found by repeating those steps with real mouse input on a copy of that project: a press in the Project
  browser or the Hierarchy selected at once, so nothing could be dragged onto a field of the selected entity's
  Inspector (plain clicks now select on release), a new renderer's empty Materials list had nowhere to drop a
  material (asset lists take drops on their first line), and a new asset had to be clicked twice before the
  Inspector showed it (it is selected when made). Headless UI tests pass input to the same code but begin
  from the state a test sets up: check reported editor bugs in the window, from the user's steps.

- 2026-12-09 — From the same hand-made project: animator states and parameters are renamed in the
  Inspector (a double click on the name; `animation.renameState`, `animation.renameParameter`, with the
  transitions, conditions and default state following), and the Lua API gained what a character that turns
  towards its movement needs: `Quat.RotateTowards`, `Quat.FromToRotation`, `Vec3.RotateTowards`,
  `SignedAngle`, `ProjectOnPlane`, `ClampMagnitude` and `SmoothDamp`, `Mathf.MoveTowardsAngle`, `SmoothDamp`
  and `SmoothDampAngle` (two results: the value and the velocity), `Transform:RotateAround`. The script
  that prompted it passed a direction to `Transform:LookAt`, which takes a point, and moved with
  `Translate`'s default space, the entity's own: `Docs/ScriptingAPI.md` has a "Moving and turning" section
  now, and `LookAt`'s description says what it takes.

- 2026-12-09 — The same project, next step: gravity. A Rigidbody added to the model's empty parent fell
  through the floor and nothing said why (a body without a collider is legal, and the editor was silent).
  Now the Inspector notes on the component's card what the simulation will do that is rarely meant
  (`GetPhysicsSetupNotes`: a Rigidbody nothing can touch, what a Character Controller ignores, a mesh
  collider replaced by its hull), the Scene view always outlines the selection's colliders (a capsule can
  be sized against its model without the scene-wide toggle), Freeze Position and Freeze Rotation are X, Y
  and Z checkboxes instead of a three-element list with add and remove buttons
  (`FieldPresentation::AxisToggles`; `boolean[]` in Lua), a disabled script's card says so, and Lua finds
  things below and above an entity (`Entity:FindChild`, `FindDescendant`, `GetComponentInChildren`,
  `GetComponentInParent`: the model's Animator from the entity that moves it). `Docs/ScriptingAPI.md` has
  "Gravity, floors and jumping": which component moves what, and two whole player behaviours (Character
  Controller, Rigidbody) that the Lua tests run word for word.

- 2026-12-10 — Findings from building a tutorial platformer (Super Jump), phase 1: the build identity names
  the engine's sources instead of the commit (`cmake/GenerateBuildInfo.cmake` hashes the engine folders'
  git tree hashes). A commit that changed one file under `Scripts/` had made the editor and the game player
  strangers to each other, and both had to be rebuilt before a game could be exported.
- 2026-12-10 — Phase 2: characters ride what they stand on (`CharacterController.RideMovingGround`, on by
  default, as in Unreal and Godot; Unity leaves it to scripts): platforms, lifts and turntables, moved by
  physics or by their transform, at any frame rate. `GetGroundVelocity` lets a script keep the speed in a
  jump. Fixed on the way: `MovePosition(transform.position + velocity * dt)` in `OnFixedUpdate` moved an
  interpolated body at half that velocity, because the transform showed the previous step there; it shows
  the simulated pose now.

- 2026-12-10 — Phases 3 and 4: prefab instances follow their prefab (`Docs/Design/Prefabs.md`). Applying an
  instance updates the others in the open scene in the same undo step, a prefab file changed outside the
  editor does too, and scenes catch up when they are opened or loaded; each instance keeps the values it has
  of its own, which scene files record (`PrefabInstance.Overrides`). Applying keeps the prefab's entity IDs
  (its instances' links went stale), name and place (they became the applied instance's: new instances
  appeared there); an instance of another prefab inside a prefab stays linked to its own; reverting keeps
  entity IDs; `prefab.info` lists the overrides. In Super Jump's level, changing one coin now changes all 42.
- 2026-12-10 — Phase 5, small things that cost time: every component has `.entity` in Lua; glTF models have
  the Flip Facing import setting (their front is +Z by their standard); `ui.create` makes buttons without a
  label and takes a texture; `play.wait` and `play.step` say how play ended, with `Application.Quit`'s code;
  the editor's Play mode has saved data of its own (Prefs, rebound controls: a test run had put its time on
  the player's title screen; what earlier runs in the editor saved stays with the player's); `entity`,
  `entities` and `instance` (`asset`, `assets`) stand for one another in commands; `Scripts/melaphyre.py`
  prefers a Release editor built from the same sources.
- 2026-12-10 — Scripts' `OnUpdate` and `OnLateUpdate` see interpolated bodies where this frame draws them
  (`PhysicsScene::OnAfterFixedUpdates`), so a camera that follows one is no longer a frame behind.
  GameplayDemo's "the chain swings" check compared two moments a second apart, nearly one swing, and passed
  or failed by a frame; it measures how far the chain gets within that second now.
- 2026-12-10 — Phase 6, smaller games: a project setting for texture compression and size that textures set to
  `Project` (the new default) follow, on for new projects; `asset.setImportSettings` takes several assets or a
  folder; meshes import within a triangle budget and generate their LOD levels (`MaxTriangles`, `LODLevels`;
  meshoptimizer 1.3); an export reports what takes its space and leaves the editor's files out.
- 2026-12-10 — Phase 7, scripting: C# plugins query scenes (tags, components, roots, children, parents), change
  names, tags, layers, activation and parents, instantiate prefabs, load scenes and keep preferences (`Scene`,
  `Entity`, `Prefs`: what Lua has); `lua.check` warns about uses of the engine's API that cannot work (misspelled
  members and components, dots for colons, writes to read-only members).
- 2026-12-10 — Phase 8, look and onboarding: a `Fog` component (distance and height, over the sky, sprites, text and
  particles too); models' `VerticalRootMotion: Drop`; characters stand in their default state's first frame
  while editing; a 3D platformer template (`project.create {"template": "3DPlatformer"}`) with a character script for
  any model; exports can bring the .NET runtime along (`bundleDotNet`).
- 2026-12-10 — `Projects/SuperJump`, a 3D platformer written as a tutorial (commented scripts, a C# plugin, its art
  tools): its self-test, a bot that plays the level to the goal, runs in "Sample games" and CTest.

## Known gaps

- Prefabs (`Docs/Design/Prefabs.md` §6): whole instances are applied and reverted (no single value); the
  Inspector does not mark overridden fields; no variants and no editing of a prefab in a scene of its own; a
  change an outer prefab makes to the instances of other prefabs inside it reaches only new and reverted
  instances of it.
- Picking (editor views): blended (`Blend`) objects write no pick ID (only the depth prepass does), so clicks and
  drops that need the entity under the cursor go through them. A renderer drawn with a material override (the
  Scene view's drag preview) is picked by its geometry, also where its own masked material cuts holes: a
  material dropped over such a hole goes to that renderer, as the label and the preview said, not to what shows
  through the hole.
- Instancing (`Docs/Design/Instancing.md` §9): culling and batching run on the CPU per instance (no GPU
  culling or indirect draws); one instance record per submesh of a renderer; skinned renderers are never
  batched (each has its own skinned vertex buffers); blended objects batch only with their neighbours in
  back-to-front order.
- Scene: creating or destroying any entity rebuilds the cached hierarchy order of the whole scene (2 ms at
  40,000 entities, 15 ms at 200,000 per frame that spawns; `Docs/Design/Instancing.md` §7); an incremental
  update would make spawning next to large scenes cheap.
- Fog (`Docs/Design/SceneRenderer.md` §14.4): one colour for the whole scene (none from the sky or the sun), no volumes,
  no light shafts; a game without a skybox must match its background colour to the fog itself.
- LOD (`Docs/Design/Instancing.md` §5.6, §7, §9): levels switch without a cross-fade (no dithered
  transition); generated levels (`LODLevels`) simplify every mesh of a model by the same share, without the
  error each level would show deciding its distance; shadow maps use the level the camera's view selected; the selection runs on the
  main thread and hidden levels are still entities in the walk (the demo's 10,000 objects: level with no LOD;
  50,000: 18 % faster).
- Materials (`Docs/Design/Materials.md` §1): no shader graph; surface functions only (no vertex functions
  such as wind or displacement, no custom lighting functions; toon shading is an Unlit surface reading
  `GetMainLight`, without shadows); two shading models (no subsurface, cloth or clear coat); no `#include` of
  project files; no per-renderer parameter overrides (Unity's MaterialPropertyBlock: scripts make material
  instances); float, vector, colour and 2D texture parameters only (no integers, matrices, arrays, cube or
  3D textures), at most 32 values and 4 textures; no user keywords (permutations); shaders compile on the
  main thread at import (about a second for the 15 programs, once per change; Windows limits each dxc run's
  memory, other systems only its time); the Inspector has no
  per-parameter reset button (`material.set` with null resets).

(Every `TODO` in code must reference an entry here.)

- Lua debugger (`Docs/Design/LuaDebugger.md` §12): DAP threads are the Lua threads of the stopped state
  (coroutines a script created appear only when they are the stopped one); errors inside a script's
  `coroutine.wrap` stop where they leave the wrapper (uncaught), not at the throw point; no function or data
  breakpoints, no "step into target"; the game player's window is not redrawn while stopped; JSON-RPC
  batches and `editor.batch` are answered when they finish, not early at a stop; a `debug.*` wait runs its
  frames back to back without redrawing the window (like `play.wait`); the Debugger window edits
  breakpoint conditions only through `debug.setBreakpoints` (the gutter adds plain breakpoints); C# plugins
  are debugged with .NET's own debuggers.

- Input actions (`Docs/Design/InputActions.md` §1): gamepad controls read every connected pad (no per-player
  device assignment for local multiplayer); no interactions (hold, double tap), processors beyond dead zone
  and scale, control schemes, touch or pen; scripts poll (no action callbacks); map enable flags belong to
  each scene (`Scene.Load` starts with the project's); interactive rebinding never takes mouse motion and
  takes whole sticks for Vector2 slots (no stick directions as buttons); the editor's Input page edits
  paths as text with a control menu (no "press a key" field in the editor).
- Physics joints (`Docs/Design/Joints.md` §1): no configurable six-degree-of-freedom joint, soft limits on
  hinges and sliders, swing twist motors, joints on characters, ragdoll or vehicle helpers, per-axis break
  thresholds or projection; the Scene view draws anchors but has no handles to drag them (the Inspector and
  `joints.create` place them); C# plugins receive joint breaks but no collision or trigger events.
- Audio mixer (`Docs/Design/AudioMixer.md` §1): no reverb (miniaudio's core has no reverb node and a
  hand-written one is out of scope), no effect zones (scripts toggle bus effects from triggers),
  snapshots, sends, side-chain ducking, compressors, limiters or meters; an effect's type and delay time
  are fixed while the mixer runs; runtime volumes are not saved for the player (games use `Prefs`); the
  Inspector's Output Bus is a text field (no menu of the buses).
- Profiler (`Docs/Design/Profiler.md` §13): Jolt's job threads and miniaudio's device thread record no
  scopes (their cost shows on the main thread); heap allocations are not counted; start-up and shut-down are
  outside frames; GPU timelines lay passes end to end (durations only, NVRHI reads 32-bit timestamps); no
  in-game overlay and no GPU timings of uploads outside frames; Lua samples cannot span a `coroutine.yield`;
  stepped captures serialize CPU and GPU (live captures measure the pipelined loop).
- Navigation (`Docs/Design/Navigation.md` §1): one tile per surface (no tiled or streamed navmeshes; large
  levels need a coarser VoxelSize) and one navmesh per scene; one agent size, no area types or costs, no
  off-mesh links (jumps, ladders), no dynamic obstacles, carving or run-time re-baking, no NavMeshModifier or
  NavMeshLink components; agents do not use root motion.

- Terrain, D3D12 backend, multi-viewport editor windows: out of scope for 1.0 (see Architecture §1).
- Networking (`Docs/Design/Networking.md` §12): no encryption or authentication (play on trusted
  networks); IPv4 only; a session ends with its scene (no networked `Scene.Load`); no client-side
  prediction, lag compensation or rollback (clients see the server 0.1 s late); no interest management
  or delta compression (every client gets every networked entity); host names resolve synchronously in
  `Connect`; at most 1,024 clients. C# message data is JSON whose entities are ID strings, not
  translated between peers. `network.launchClient` runs the project from source without C# plugins.
  The editor has no network panel (commands and Project Settings only). Tested on Windows and Linux
  (WSL 2); macOS only through CI.
- Linux: builds and passes every suite on Ubuntu 26.04 under WSL 2 (GCC 15 Debug and Release, Clang 21
  Debug) and on GitHub's Ubuntu 24.04 runners (GCC 13 Debug, `linux.yml`): GPU suites on Mesa's
  lavapipe, shaders compiled by Microsoft's Linux `dxc` release. Not verified there: a hardware Vulkan
  driver, audio output (the distribution had no PulseAudio/ALSA library, so miniaudio used its Null
  backend), a native desktop session (one windowed run under WSLg worked), `xdg-open` (`OpenURL`,
  `RevealInFileBrowser`), ARM64, and distributions other than Ubuntu. Exported games link the build
  machine's glibc and libstdc++ dynamically (no portable runtime bundle).
- macOS: every suite passes in CI on Apple Silicon runners, which have no Vulkan device, so the GPU
  suites skip there. Unverified: rendering through MoltenVK, windowed runs and the editor on a Mac
  display, Intel Macs, `.app` bundles and signing.
- Renderer (RHI): GPU device-loss recovery (1.0 closes the application); async compute/copy queues
  (NVRHI does no queue-family ownership transfers); `VK_KHR/EXT_swapchain_maintenance1` (present
  fences, present-mode changes without recreation); HDR / wide-gamut swapchains; pipeline cache
  persistence (NVRHI's `VkPipelineCache` is not exposed); hosts whose first host-visible memory
  type is not coherent are rejected, not supported.
- Renderer (RHI), not yet verified: macOS (MoltenVK portability paths), Linux hardware drivers and
  native X11/Wayland sessions (lavapipe headless and one WSLg window only), present modes other
  than FIFO/IMMEDIATE, surface-lost recreation, minimize/restore (the automated window test
  resizes and toggles VSync but cannot minimize), mixed-DPI monitors.
- Physics: collider and rigidbody fields, scale and transforms are still compared per body every
  step (bitwise; each body's world matrix is recomputed from its ancestors, O(bodies × depth)),
  because component structs and transforms may be written directly without a notification.
- Build: the GCC/Clang AddressSanitizer flags (`MP_ENABLE_ASAN`) are written but have only run with
  MSVC; there LeakSanitizer is on by default and may need suppressions for vendored libraries.
- Physics: collision Stay events carry no impulse (Jolt exposes no solved impulses); joints, soft
  bodies, vehicles and ragdolls are out of scope for 1.0 (`Docs/Design/Physics.md` §1).
- Assets: background imports run only in the windowed editor and only for importers without text
  references (textures, glTF, FBX, fonts, environment maps; scenes, prefabs, `.mat`, scripts and audio stay on
  the main thread); skeletons are still loaded synchronously by the renderer. The import cache keeps audio
  clips, scripts, scenes, prefabs, `.mat` and `.controller` files out (cheap or source-backed), and
  remembers file hashes by size and modification time within one frame only.
- Assets: CFF-flavoured OpenType fonts are refused (stb_truetype's SDF ignores cubic outlines); KTX2/BasisU,
  WebP, Draco and meshopt glTF data and morph targets in glTF are not supported (ignored or reported).
- Assets (FBX): no blend shapes, cameras or lights; one skin per mesh; separate roughness and metalness
  maps are dropped (the engine packs them in one texture); sub-asset handles follow keys only (renaming
  objects keeps handles, reordering them in the authoring tool does not); takes are baked at a fixed rate
  (no curve import); `FlipFacing` is per file (no automatic detection of where characters face), and a model
  instantiated before the setting changed keeps the node transforms it was made with: edit mode shows its
  old facing until an animation poses it (instantiate it again).
- Assets: exported games carry one archive (no splitting into several archives or patches, no streaming
  installs); archive entries above 2 GiB are refused; compressed entries are inflated whole (only stored
  entries stream in place); Lua scripts, scenes, materials and audio ship as sources (not cooked).
- Assets: texture compression has no per-platform override like Unity's; one texture encodes on one thread; no BC6H for HDR data, no BC1/BC3 for older
  GPUs and no ASTC/ETC for mobile; 16-bit sources lose their extra precision when compressed.
- Particles: CPU simulation on the main thread only (no GPU simulation, no worker threads); unlit, hard-edged
  billboards (no lit or soft particles, no mesh particles, trails/ribbons, collision, sub-emitters, lights,
  external force fields or inherited emitter velocity); start values and rates are constants or random
  ranges (no curves over the system's duration), start size and rotation are uniform (no 3D); shapes have no
  position/rotation offsets and no mesh or edge shapes; gradients blend combined colour-and-alpha keys
  linearly (no separate alpha keys, no fixed mode); curves are linear key lists (no tangents, no graphical
  curve editor); texture sheets take the texture's grid sprites (no explicit sprite list); there is no
  particle material type (a texture, a blend mode and an intensity). Blended particles sort per emitter and
  emitters sort by their bounds' centre, so effects that interpenetrate can draw in the wrong order.
  Systems with `Seed: 0` spawned at run time get random entity IDs and so different patterns per run.
  `Simulate` and prewarm bound their work (only the last two lifetimes, at most about 10 million
  particle updates), so systems with hundreds of thousands of particles fast-forward in coarse steps
  (less exact paths), in one frame (the editor preview does not spread a prewarm over frames).
  Noise costs about three times the plain update.
- Animation: no blend trees, layers or avatar masks; no IK, no retargeting between skeletons (clips
  bind to bones by name), no animation events and no `KHR_animation_pointer`; state speeds are not
  negative; root motion is horizontal translation and yaw only; controllers are edited as lists in the
  Inspector (no graph editor) and the edit-mode preview shows one state (no crossfades). Every Animator
  writes its bones' transforms each frame and every SceneRenderer skins its visible instances again
  (no internal-pose mode, clip compression or animation LOD). A skinned mesh is culled with one winding,
  so a skeleton whose bones mirror differently from one another shows some faces inside out. Tweens are
  Lua-only (C# has none).
- Assets: model instances are plain entities (no prefab-like link to their model for apply/revert);
  "Extract Material" (writing `MaterialRemaps`) waits for the editor command layer.
- Assets: plugin assemblies are a placeholder type (memory assets created by code): C# plugins live in
  the project's `Plugins/` folder, outside the asset database.
- Assets: moves made outside the editor without the `.meta` are matched by content hash only for files
  the asset database has hashed (all registered files after a scan).
- Scripting: `LogEntry` records no source location (script file and line) for click-to-open in a
  console.
- Scripting hosts: the editor's Play mode records `Application.targetFrameRate` but does not cap its
  own loop (like Unity's editor); the player honours it.
- Runtime: a confined cursor stays visible (GLFW has no hidden-and-confined mode); `Screen` sizes are
  window screen coordinates (equal to pixels on Windows and X11, points on macOS).
- Scripting: camera conversions use the whole view (cameras have no viewport rectangles) and ignore
  the camera's scale; material copies made by scripts live until Play stops (also when their entity
  is destroyed, as in Unity).
- Scene: `Scene::SetComponentField` notifies systems (`ISceneSystem::OnComponentChanged`) and the
  command layer writes fields through it (undo restores notify too); code that writes component
  structs directly does not notify `OnComponentChanged`.
- C# plugins: mirrored plugin commands validate parameters with the command layer's JSON Schema subset;
  keywords outside it are logged once and not checked.
- C# plugins: a game exported without `bundleDotNet` needs the .NET runtime installed; the bundled one is the whole
  framework of the exporting machine (no trimming, no other platform's).
- Export: `build.export` runs synchronously (async commands are a gap: the editor waits, without
  progress or cancel); macOS `.app` bundles and an icon/version resource for the executable are not
  made.
- C# plugins: `dotnet build` runs synchronously on the main thread (the editor stalls while a changed
  plugin builds); builds need the .NET SDK 10+ (net10.0), so .NET 8/9 runtimes cannot run plugins.
- C# plugins: Linux is verified with Ubuntu's own SDK package (host pack `ubuntu.26.04-x64`, static
  `libnethost.a`); Microsoft's `linux-x64` pack and the macOS path are not (macOS with Homebrew may
  need `DOTNET_ROOT` [unverified]); Windows host packs before 11 use
  `nethost.dll` (that path is not exercised on this machine, which has pack 11).
- C# plugins: the managed API has no mouse/gamepad input, audio, camera, assets, `Scene.Load`, local
  transforms, scale, hierarchy queries or messages to Lua behaviours yet; with several scenes playing at
  once, plugins get every scene's callbacks without knowing which (the context scene tells native
  calls); a plugin's native dependencies load from their path and stay locked during a rebuild.
- Renderer (SceneRenderer): render targets belong to each SceneRenderer (the design's transient pool
  shared between viewports and memory aliasing are not built); GPU timer queries per pass are not
  recorded (`SceneRendererStats` holds CPU counts); no golden-image tests and no GPU round-trip test of
  the interop structures (the C++ side is checked by static_asserts); quality settings
  (`SceneRendererSettings`) are per renderer until the project settings own them.
- Renderer (SceneRenderer) picking: only opaque and alpha-masked meshes and editor icons write entity IDs;
  blended meshes and text are not pickable yet (the design's `Text.hlsl` pick permutation). Picks report
  the UUID of the frame they were taken from; callers check that the entity still exists.
- Renderer (SceneRenderer) simplifications: GTAO denoises with a depth-aware 3x3 blur instead of
  XeGTAO's packed-edge denoiser; world-space text is sorted among itself and drawn after transparent
  meshes; blended materials cast alpha-tested shadows; editor icons are procedural shapes (not Font
  Awesome glyphs); selection colours are fixed.
- Renderer (SceneRenderer): texture pixels are released after upload unless `ReadWrite` is set, so a
  texture whose GPU copy is dropped while the same asset object stays loaded (an asset manager made
  active again) falls back to a default texture with a warning until the asset reloads.
- Renderer (SceneRenderer), out of scope for 1.0 (Design/SceneRenderer.md §1): clustered lighting
  (more than 256 lights per view), order-independent transparency, MSAA/TAA, SSR, volumetrics, BCn
  texture compression, GPU-driven culling.
- Editor UI: named user layouts (Save Layout / Delete Layout) are not built, only the four presets and
  the per-project ini; "Maximize on Play" is stored but does not maximize the Game view; Help has no links
  to the generated docs.
- Editor UI: thumbnails exist for textures, environment maps and materials only (models, meshes and
  prefabs show type icons); texture thumbnails decode on the main thread (two per frame) and have no disk
  cache (`Library/Thumbnails`); images over 64 megapixels and HDR images over 16 megapixels (8K
  HDRIs) get no thumbnail; the Poly Haven browser lists results without thumbnails and its network
  commands block the main thread.
- Editor UI: picking selects the clicked entity (not a prefab instance's root first); marquee selection
  intersects projected bounds on the CPU instead of reading the ID target region; asset drops land on the
  y = 0 plane within reach of the view, else under the cursor at the pivot's depth (no depth readback,
  no ghost marker), and a drop of several assets selects only the last object made; multi-selection uses
  click/Ctrl/Shift logic (no box selection in the Hierarchy or the Project grid).
- Editor UI: Preferences have no "load the last project on start" (the windowed editor opens the Project
  Launcher; automated windowed runs must not open the user's project), gizmo axis colours, camera
  acceleration, grid opacity, .NET SDK path, Poly Haven offline mode or Remote Control section (the RPC
  server follows the command line: `--serve`, `--port`, `--no-rpc`). Closing a minimized window with
  unsaved changes waits for a prompt that only shows once the window is restored (a second close quits
  with a recovery file).
- Editor UI: Hierarchy expansion, component collapse states (kept per component type for the session)
  and the inspector lock are not persisted;
  script properties are edited for one selected entity at a time; quaternion fields show the transform's
  own Euler hint (no `QuatToEulerDegreesNear` continuity for edits from gizmos or scripts).
- Editor UI: the Console has no source filter control and shows file:line only for `.lua`/`.cs` paths
  without spaces; asset inspectors for textures (channel preview, mips), audio clips (preview playback),
  fonts and plugin assemblies show import settings only; the file dialog lists folders synchronously.
- Editor UI: there is no background task manager: exports, imports and downloads run synchronously in
  the frame that starts them.
- Remote control: view screenshots and picks read back synchronously (the design's one-or-two-frame
  asynchronous readback and PNG encoding on a worker are not built); headless editors without a GPU
  have no viewport service (`view.*` answers `ViewUnavailable`).
- Remote control: no asynchronous commands, `session.cancel`, progress notifications or MCP
  `notifications/cancelled` (`Docs/Design/RemoteControl.md` §6.7, §9.8): long commands
  (`play.wait`, `hdri.download`) hold the main thread up to their limits.
- Remote control: `lua.exec` in edit mode snapshots every entity for its undo step (O(scene)).
- Remote control, needs a `Scene` API: in play mode a destroy is deferred to the end of the frame, so
  undo/rollback before the next frame cannot cancel it (a pending entity already counts as gone);
  `entity.duplicate`/`entity.paste` of several roots remap references only within each root (one
  shared mapping needs a multi-root copy); attaching or detaching one script in play mode restarts
  the entity's other behaviours (the script component is replaced as a whole).
- Remote control: `component.setField` round-trips the whole field through JSON, so an array that
  holds a destroyed entity or a deleted asset fails even when another element is edited;
  `hdri.apply` does not undo its download and always uses `Assets/HDRI`; the Poly Haven download is
  read whole into memory to verify it.
- Remote control: a project switch whose asset scan fails leaves no project open but keeps the failed
  project's lock; two CLIs auto-starting the same project at once share the winner's editor but the
  loser truncates `Library/Logs/EditorHeadless.log`; on POSIX, `Process::Run` with stdin input can
  block if a daemonized grandchild keeps the pipe open without reading.
- Audio (editor with an audio device): sounds started by stepped frames (`play.step`/`play.wait` while
  paused) wait until play resumes, and very long stepped sessions can still reach the voice limit there;
  offline engines (headless editors, machines without a device) follow play frames exactly.
- Build identity: without git (or outside a git checkout) every build is `<version>+unknown` and an
  export can only match the runtime by version (it warns); files ignored by `.gitignore` inside the engine
  folders do not count towards the changes digest.
- 2D sprites: unlit only (no lit or normal-mapped sprites), no sprite animation (flipbooks are scripts
  changing `sprite`), no packing sprite atlas (sheets are cut on a grid; arbitrary rectangles per sprite are
  not supported), no tiled draw mode; sprites draw after transparent meshes instead of being sorted with
  them by depth; the 2D renderer samples sprite textures clamped, point or linear by their `Filter` (their
  wrap and anisotropy settings are ignored).
- UI: canvases are screen-space only (no world-space canvases); nested canvases are plain elements (no
  own sort order); layout groups size children from their own size or `LayoutElement` (no content-driven
  sizes such as text's preferred size, no `ContentSizeFitter` or aspect fitter); text has no overflow
  modes (ellipsis, truncate), best fit, rich text or text input; masks clip to rectangles (the bounding box
  of a rotated mask), not to sprite shapes; a scene without a camera draws only its screen canvases (no
  screen-space `TextRenderer`s); canvases with more than 1024 draw commands keep their paint order (more
  draw calls) instead of being batch-ordered.
- UI events: no toggle groups, dropdowns or input fields; a slider jumps to the pointer (no grab offset on
  its handle); a scroll rect's content must be a direct child of its viewport and is not driven by a layout
  group; scroll views clamp (no elastic movement) and do not scroll to reveal the focused element; one
  pointer (no multi-touch); the pointer counts only after the mouse moved or clicked; arrows along a
  focused slider always change its value.
- UI editing: Scene view clicks do not pick sprites or UI elements (the GPU ID buffer has only meshes and
  icons; select them in the Hierarchy), and there is no rect tool (handles that move and size UI elements
  in the Scene view): the Inspector and `ui.setRect` do that.
- UI scripting: C# plugins reach the UI components' fields and methods through `ComponentProxy` only (no
  managed `UI` class: focus, listeners and the factories are Lua-only); listeners belong to their element,
  not to the behaviour that added them (a listener whose closure uses a destroyed entity fails once and is
  removed); `Screen.fullScreen` switches between a window and borderless fullscreen (no exclusive
  fullscreen or resolution changes).
- Remote control: project files outside `Assets/` are listed, read, written and deleted, but `asset.info`,
  `asset.rename`, `asset.move` and `asset.duplicate` stay asset-only.
