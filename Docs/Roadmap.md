# Roadmap and status

Each phase ends with a review, a green `Scripts/test.py`, and a merge into `main` pushed to
`origin`. Status markers: ✅ done · 🔄 in progress · ⏳ planned.

| Phase | Scope | Status |
|-------|-------|--------|
| 0. Bootstrap | Repository + local remote, vendored dependencies, fonts, HDRIs, architecture, AGENTS.md | ✅ |
| 1. Foundation | CMake build (presets, Dist config, warnings), `Scripts/*.py`, Core (Application, Window, Events, Input with injection, Log + ring buffer, Assert, UUID, FileSystem, Platform services), Reflection (`Value`, registry), all component structs + registration, Scene/Entity (hierarchy, world transforms, systems, copy), YAML scene + prefab serialization, test infrastructure | ✅ |
| 2. Subsystems I | Vulkan device + swapchain + headless, shader pipeline, ImGui on NVRHI · Assets (meta files, registries, importers: textures, HDR, glTF, audio, fonts, scripts; built-ins) · Physics (Jolt) · Audio (miniaudio) · Lua core (state, behaviours, properties, math types, lifecycle) | 🔄 |
| 3. Subsystems II | SceneRenderer (PBR, IBL, PCSS shadows, GTAO, bloom, tonemapping, FXAA, text, debug draw, editor overlays, picking, screenshots) · full Lua API + docs + coverage · C# plugins · command layer + JSON-RPC + CLI + MCP + headless batch · runtime + export | ⏳ |
| 4. Editor | Unity-style editor UI on the command layer (hierarchy, inspector, project, console, scene/game views, gizmos, undo/redo, play mode, lighting, settings, build, Poly Haven browser) · FeatureTest project · end-to-end tests | ⏳ |
| 5. Hardening | Cross-module review, portability audit (GCC/Clang/macOS by construction), performance pass, docs and skills complete | ⏳ |
| 6. Acceptance | Build a complete sample game only through the AI-control tools; fix every gap found | ⏳ |

## Log

- 2026-12-04 — Phase 0: repository created, dependencies vendored (see `Melaphyre/vendor/README.md`).
- 2026-12-05 — Design research for Phases 2–4 in `Docs/Design/` (RHI, scene renderer, assets, physics,
  audio, scripting, editor, remote control; the C# plugin design is still to be written).
- 2026-12-05 — Phase 1: build system, Core, reflection, components, scene, serialization, prefabs and
  projects; 91 test cases green in Debug and Release.

- 2026-12-05 — Phase 2 Lua core (`feature/scripting`): sandboxed Lua state per running scene,
  behaviours with typed Properties and overrides, lifecycle, coroutines, the Phase 2/3 core API
  (math, Mathf, Time, Input, Debug, Scene, Entity, Transform, generic components and methods,
  Application, Prefs), the binding extension point, hot reload of definitions, generated LuaLS
  annotations and `Docs/ScriptingAPI.md`, and the Lua test harness with the API coverage test.

## Known gaps

(Every `TODO` in code must reference an entry here.)

- Skeletal animation, terrain, networking, D3D12 backend, multi-viewport editor windows: out of
  scope for 1.0 (see Architecture §1).
- Linux and macOS: the POSIX platform layer is written but has only been compiled on Windows so
  far; build and test it on Ubuntu 24.04 and macOS before declaring them supported.
- `Docs/Design/CSharpPlugins.md` is missing (the research run was cut short); write it before the C#
  plugin work starts.
- Scripting: `Time.unscaledTime`/`unscaledDeltaTime` are derived from the scaled step, so they stop
  while `Time.timeScale` is 0; `Scene` should report the raw frame time to systems.
- Scripting: component field writes from Lua go through `FieldInfo::Set` but raise no scene change
  notification (the scene has no shared "set field" path yet); systems must re-read fields.
- Scripting: `Physics`, `Audio`, `Camera`, `Assets`, `Material`, `Screen`, `Scene.Load`,
  `Plugins.Call` bindings, the physics → `ScriptSystem::DispatchCollision/DispatchTrigger` wiring,
  the edit-mode `lua.exec` context, `LogEntry` source locations for click-to-open, and the project
  settings feeding `ScriptSettings` are Phase 3 integration work.
