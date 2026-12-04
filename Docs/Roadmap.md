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

## Known gaps

(Every `TODO` in code must reference an entry here.)

- Skeletal animation, terrain, networking, D3D12 backend, multi-viewport editor windows: out of
  scope for 1.0 (see Architecture §1).
- Linux and macOS: the POSIX platform layer is written but has only been compiled on Windows so
  far; build and test it on Ubuntu 24.04 and macOS before declaring them supported.
- `Docs/Design/CSharpPlugins.md` is missing (the research run was cut short); write it before the C#
  plugin work starts.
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
