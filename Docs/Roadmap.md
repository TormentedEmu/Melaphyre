# Roadmap and status

Each phase ends with a review, a green `Scripts/test.py`, and a merge into `main` pushed to
`origin`. Status markers: ✅ done · 🔄 in progress · ⏳ planned.

| Phase | Scope | Status |
|-------|-------|--------|
| 0. Bootstrap | Repository + local remote, vendored dependencies, fonts, HDRIs, architecture, AGENTS.md | ✅ |
| 1. Foundation | CMake build (presets, Dist config, warnings), `Scripts/*.py`, Core (Application, Window, Events, Input with injection, Log + ring buffer, Assert, UUID, FileSystem, Platform services), Reflection (`Value`, registry), all component structs + registration, Scene/Entity (hierarchy, world transforms, systems, copy), YAML scene + prefab serialization, test infrastructure | ✅ |
| 2. Subsystems I | Vulkan device + swapchain + headless, shader pipeline, ImGui on NVRHI · Assets (meta files, registries, importers: textures, HDR, glTF, audio, fonts, scripts; built-ins) · Physics (Jolt) · Audio (miniaudio) · Lua core (state, behaviours, properties, math types, lifecycle) | ✅ |
| 3. Subsystems II | SceneRenderer (PBR, IBL, PCSS shadows, GTAO, bloom, tonemapping, FXAA, text, debug draw, editor overlays, picking, screenshots) · full Lua API + docs + coverage · C# plugins · command layer + JSON-RPC + CLI + MCP + headless batch · runtime + export | ⏳ |
| 4. Editor | Unity-style editor UI on the command layer (hierarchy, inspector, project, console, scene/game views, gizmos, undo/redo, play mode, lighting, settings, build, Poly Haven browser) · FeatureTest project · end-to-end tests | ⏳ |
| 5. Hardening | Cross-module review, portability audit (GCC/Clang/macOS by construction), performance pass, docs and skills complete | ⏳ |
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

## Known gaps

(Every `TODO` in code must reference an entry here.)

- Skeletal animation, terrain, networking, D3D12 backend, multi-viewport editor windows: out of
  scope for 1.0 (see Architecture §1).
- Linux and macOS: the POSIX platform layer is written but has only been compiled on Windows so
  far; build and test it on Ubuntu 24.04 and macOS before declaring them supported.
- Renderer (RHI): GPU device-loss recovery (1.0 closes the application); async compute/copy queues
  (NVRHI does no queue-family ownership transfers); `VK_KHR/EXT_swapchain_maintenance1` (present
  fences, present-mode changes without recreation); HDR / wide-gamut swapchains; pipeline cache
  persistence (NVRHI's `VkPipelineCache` is not exposed); hosts whose first host-visible memory
  type is not coherent are rejected, not supported.
- Renderer (RHI), not yet verified: Linux/macOS (MoltenVK portability paths), present modes other
  than FIFO/IMMEDIATE, surface-lost recreation, minimize/restore (the automated window test
  resizes and toggles VSync but cannot minimize), mixed-DPI monitors.
- `Docs/Design/CSharpPlugins.md` is missing (the research run was cut short); write it before the C#
  plugin work starts.
- Physics integration: the asset system must connect `PhysicsSystem::SetMeshColliderProvider`
  (mesh colliders report "no mesh data provider" until then) and call
  `PhysicsSystem::InvalidateMeshCollider` when a mesh is reloaded.
- Physics: `EngineSpecification::PhysicsWorkerThreads` has no `--physics-threads` command-line
  option yet (needs `ParseApplicationCommandLine` / the apps).
- Physics: there is no `Time::IsInFixedUpdate()`; `CharacterController.Move` without a `deltaTime`
  argument uses the scene's last frame time, so scripting should pass the fixed step when called
  from `OnFixedUpdate`.
- Physics: activation and parent changes are found by polling every fixed step
  (O(physics entities × depth)); a scene notification would make it O(changes) (Phase 5
  performance pass). Removing a body scans all tracked contact pairs.
- Physics: collision Stay events carry no impulse (Jolt exposes no solved impulses); joints, soft
  bodies, vehicles and ragdolls are out of scope for 1.0 (`Docs/Design/Physics.md` §1).
- Assets: imports are synchronous on the main thread (no async queue) and there is no import-artifact
  cache (`Library/Artifacts`): every editor session imports from source files.
- Assets: CFF-flavoured OpenType fonts are refused (stb_truetype's SDF ignores cubic outlines); KTX2/BasisU,
  WebP, Draco and meshopt glTF data, BCn texture compression and skeletal animation / morph targets in
  glTF are not supported (ignored or reported).
- Assets: model instances are plain entities (no prefab-like link to their model for apply/revert);
  "Extract Material" (writing `MaterialRemaps`) waits for the editor command layer.
- Assets: plugin assemblies are a placeholder type (memory assets created by code) until the C# plugin
  system defines how it registers them; the `AudioClip` importer belongs to the Audio module.
- Assets: moves made outside the editor without the `.meta` are matched by content hash only for files
  the asset database has hashed (all registered files after a scan).
- Scripting: `Plugins.Call` (C# bridge), the edit-mode `lua.exec` context, `LogEntry` source
  locations for click-to-open, and the project settings feeding `ScriptSettings` are Phase 3
  integration work.
- Scripting hosts: the runtime player and the editor must implement `ScriptEngine`'s host services:
  `SetScreenSize` (window / Game-view pixels, with `Input.mousePosition` in the same view pixels in
  the editor), `SetCursorHandler`, `SetSceneLoadHandler` (switch after the frame),
  `GetTargetFrameRate`, and `ResetHostRequests` when Play stops. Until then `Scene.Load` raises "no
  scene host is installed" and cursor and frame-rate requests are only recorded.
- Scripting: `Application.version` is the engine version: projects have no version setting yet.
- Scripting: camera conversions use the whole view (cameras have no viewport rectangles) and ignore
  the camera's scale; material copies made by scripts live until Play stops (also when their entity
  is destroyed, as in Unity).
- Scene: `Scene::SetComponentField` notifies systems (`ISceneSystem::OnComponentChanged`), but the
  editor and remote control still need to use it, and code that writes component structs directly
  does not notify; physics keeps polling fields (see above).
