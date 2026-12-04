# Melaphyre

A production-grade, Unity-style 3D game engine for Windows, macOS and Linux.

- **Renderer**: Vulkan through NVRHI; physically based materials, image-based lighting from
  HDRIs, soft (PCSS) shadow maps, GTAO ambient occlusion, HDR pipeline with bloom and tonemapping.
- **Editor**: hierarchy, inspector, project browser, console, scene and game views with gizmos,
  undo/redo, play mode, prefabs, glTF import, one-click export of a standalone game.
- **Gameplay**: entity-component scenes, Jolt physics, miniaudio 3D audio, Lua behaviours,
  C# plugins.
- **AI-controllable**: every editor operation is a command reachable over JSON-RPC, a CLI,
  an MCP server and a headless batch mode.

## Quick start

```sh
python Scripts/build.py          # needs CMake, Python 3, a C++20 compiler and the Vulkan SDK
python Scripts/test.py           # full test suite
```

Then run `build/<preset>/bin/Debug/Melaphyre-Editor`.

## Documentation

- [Architecture](Docs/Architecture.md) · [Roadmap](Docs/Roadmap.md) · [Contributor and agent guide](AGENTS.md)
- [Third-party code and licenses](Melaphyre/vendor/README.md)
