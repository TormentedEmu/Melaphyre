# Roadmap and status

Each phase ends with a review, a green `Scripts/test.py`, and a merge into `main` pushed to
`origin`. Status markers: ✅ done · 🔄 in progress · ⏳ planned.

| Phase | Scope | Status |
|-------|-------|--------|
| 0. Bootstrap | Repository + local remote, vendored dependencies, fonts, HDRIs, architecture, AGENTS.md | ✅ |
| 1. Foundation | CMake build (presets, Dist config, warnings), `Scripts/*.py`, Core (Application, Window, Events, Input with injection, Log + ring buffer, Assert, UUID, FileSystem, Platform services), Reflection (`Value`, registry), all component structs + registration, Scene/Entity (hierarchy, world transforms, systems, copy), YAML scene + prefab serialization, test infrastructure | ✅ |
| 2. Subsystems I | Vulkan device + swapchain + headless, shader pipeline, ImGui on NVRHI · Assets (meta files, registries, importers: textures, HDR, glTF, audio, fonts, scripts; built-ins) · Physics (Jolt) · Audio (miniaudio) · Lua core (state, behaviours, properties, math types, lifecycle) | ✅ |
| 3. Subsystems II | SceneRenderer (PBR, IBL, PCSS shadows, GTAO, bloom, tonemapping, FXAA, text, debug draw, editor overlays, picking, screenshots) · full Lua API + docs + coverage · C# plugins · command layer + JSON-RPC + CLI + MCP + headless batch · runtime + export | ✅ |
| 4. Editor | Unity-style editor UI on the command layer (hierarchy, inspector, project, console, scene/game views, gizmos, undo/redo, play mode, lighting, settings, build, Poly Haven browser) · FeatureTest project · end-to-end tests | 🔄 FeatureTest, runtime and export done; editor UI in progress on `feature/editor` |
| 5. Hardening | Cross-module review, portability audit (GCC/Clang/macOS by construction), performance pass, docs and skills complete | 🔄 engine hardening, ASan and Linux done; macOS unverified |
| 6. Acceptance | Build a complete sample game only through the AI-control tools; fix every gap found | ⏳ |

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
- 2026-12-06 — Paused with the editor UI (Phase 4) unfinished. `feature/editor` holds the integration
  commit (component writes through `Scene::SetComponentField`, play-mode script host services, C# plugin
  commands in the registry, `IViewportService` for `view.*`, `editor.screenshot`) and a merge of `main`;
  the uncommitted UI work in `.worktrees/editor` (panels, inspector, thumbnails, viewport, tests: not yet
  reviewed or tested) is copied to the `wip/editor-snapshot` branch. To resume: finish and test it in that
  worktree, register `build.export`/`build.run` (glue in `Melaphyre-Editor/src/Export/ExportJson.h`),
  review, merge, re-run Linux, then Phase 6.

## Known gaps

(Every `TODO` in code must reference an entry here.)

- Skeletal animation, terrain, networking, D3D12 backend, multi-viewport editor windows: out of
  scope for 1.0 (see Architecture §1).
- Linux: builds and passes every suite on Ubuntu 26.04 under WSL 2 (GCC 15 Debug and Release, Clang 21
  Debug; GPU suites on Mesa's lavapipe). Not verified there: a hardware Vulkan driver, audio output
  (the distribution had no PulseAudio/ALSA library, so miniaudio used its Null backend), a native
  desktop session (one windowed run under WSLg worked), `xdg-open` (`OpenURL`, `RevealInFileBrowser`),
  a native Linux `dxc` (the shaders were compiled by the Windows Vulkan SDK's `dxc` through WSL
  interop; Ubuntu does not package dxc), ARM64, and distributions other than Ubuntu. Exported games
  link the build machine's glibc and libstdc++ dynamically (no portable runtime bundle).
- macOS: the POSIX platform layer's macOS branches (and MoltenVK) have never been compiled or run;
  build and test them on macOS before declaring it supported.
- Renderer (RHI): GPU device-loss recovery (1.0 closes the application); async compute/copy queues
  (NVRHI does no queue-family ownership transfers); `VK_KHR/EXT_swapchain_maintenance1` (present
  fences, present-mode changes without recreation); HDR / wide-gamut swapchains; pipeline cache
  persistence (NVRHI's `VkPipelineCache` is not exposed); hosts whose first host-visible memory
  type is not coherent are rejected, not supported.
- Renderer (RHI), not yet verified: macOS (MoltenVK portability paths), Linux hardware drivers and
  native X11/Wayland sessions (lavapipe headless and one WSLg window only), present modes other
  than FIFO/IMMEDIATE, surface-lost recreation, minimize/restore (the automated window test
  resizes and toggles VSync but cannot minimize), mixed-DPI monitors.
- Editor: `Melaphyre-Editor` does not declare the engine's command-line options yet; its
  `CreateApplication` should call `DeclareEngineCommandLineOptions` before parsing and
  `ReadEngineCommandLineOptions` into its `EngineSpecification` (`--physics-threads`, as the runtime does).
- Physics: collider and rigidbody fields, scale and transforms are still compared per body every
  step (bitwise; each body's world matrix is recomputed from its ancestors, O(bodies × depth)),
  because component structs and transforms may be written directly without a notification.
- Build: the GCC/Clang AddressSanitizer flags (`MP_ENABLE_ASAN`) are written but have only run with
  MSVC; there LeakSanitizer is on by default and may need suppressions for vendored libraries.
- Physics: collision Stay events carry no impulse (Jolt exposes no solved impulses); joints, soft
  bodies, vehicles and ragdolls are out of scope for 1.0 (`Docs/Design/Physics.md` §1).
- Assets: imports are synchronous on the main thread (no async queue) and there is no import-artifact
  cache (`Library/Artifacts`): every editor session imports from source files.
- Assets: CFF-flavoured OpenType fonts are refused (stb_truetype's SDF ignores cubic outlines); KTX2/BasisU,
  WebP, Draco and meshopt glTF data, BCn texture compression and skeletal animation / morph targets in
  glTF are not supported (ignored or reported).
- Assets: model instances are plain entities (no prefab-like link to their model for apply/revert);
  "Extract Material" (writing `MaterialRemaps`) waits for the editor command layer.
- Assets: plugin assemblies are a placeholder type (memory assets created by code): C# plugins live in
  the project's `Plugins/` folder, outside the asset database.
- Assets: moves made outside the editor without the `.meta` are matched by content hash only for files
  the asset database has hashed (all registered files after a scan).
- Scripting: `LogEntry` records no source location (script file and line) for click-to-open in a
  console.
- Scripting hosts: the editor's Play mode must implement `ScriptEngine`'s host services (the runtime
  player does): `SetQuitHandler` (stop Play), `SetScreenSize` (Game-view pixels, with
  `Input.mousePosition` in the same view pixels), `SetCursorHandler`, `SetSceneLoadHandler` (switch
  after the frame), `GetTargetFrameRate`, and `ResetHostRequests` when Play stops. Until then
  `Scene.Load` raises "no scene host is installed" in the editor and cursor and frame-rate requests
  are only recorded.
- Runtime: a confined cursor stays visible (GLFW has no hidden-and-confined mode); `Screen` sizes are
  window screen coordinates (equal to pixels on Windows and X11, points on macOS).
- Scripting: camera conversions use the whole view (cameras have no viewport rectangles) and ignore
  the camera's scale; material copies made by scripts live until Play stops (also when their entity
  is destroyed, as in Unity).
- Scene: `Scene::SetComponentField` notifies systems (`ISceneSystem::OnComponentChanged`), but the
  editor and remote control still need to use it (and `Entity::SetActive` for the active flag, which
  otherwise reaches the systems one transform update later); code that writes component structs
  directly does not notify `OnComponentChanged`.
- C# plugins: the command layer must mirror `PluginManager::GetRegistry()` editor commands into its
  `CommandRegistry` (watch `GetRevision()`, wrap them in a scene-snapshot undo transaction, validate
  params against `ParameterSchema`, which the registry only checks to be an object schema).
- C# plugins: exported games are framework-dependent (the export ships `DotNet/` and the built
  plugins); self-contained deployment (bundling the runtime, app-local hostfxr) is not supported.
- Export: `GameExporter` is a library (with `ExportJson` for the command); the `build.export`/`build.run`
  editor commands that call it belong to the command layer, and `ErrorCode` still lacks `BuildFailed`
  (1501) and `BuildVerificationFailed` (1502). Exports run synchronously (async commands are a gap);
  macOS `.app` bundles and an icon/version resource for the executable are not made.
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
- Remote control after merging `main`: write component fields through `Scene::SetComponentField`
  (today `ValueJson::ApplyComponentValues` calls `FieldInfo::Set`, so systems get no
  `OnComponentChanged`); in `EditorContext` call `ScriptEngine::ResetHostRequests` when Play stops and
  install `SetScreenSize`, `SetCursorHandler` and `SetSceneLoadHandler` for play mode (`Scene.Load`
  switching the play scene); mirror C# plugin commands into the `CommandRegistry`.
- Remote control: `view.screenshot`, `view.getCamera` and `view.setCamera` answer `ViewUnavailable`
  until the scene renderer implements `IViewportService` (`EditorContext::SetViewportService`);
  `build.export`/`build.run` are not registered yet: they wrap `GameExporter::Export` with
  `ExportJson` (parameter schema, options, result and error data; `Melaphyre-Editor/src/Export`).
- Remote control: no asynchronous commands, `session.cancel`, progress notifications or MCP
  `notifications/cancelled` (`Docs/Design/RemoteControl.md` §6.7, §9.8): long commands
  (`play.wait`, `hdri.download`) hold the main thread up to their limits. The GUI's "remote control
  paused" toggle (§6.8) arrives with the editor UI.
- Remote control: `lua.exec` in edit mode snapshots every entity for its undo step (O(scene));
  `prefab.revert` recreates the instance (entity ids change).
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
