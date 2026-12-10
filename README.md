# Melaphyre

[![Linux](https://github.com/TormentedEmu/Melaphyre/actions/workflows/linux.yml/badge.svg)](https://github.com/TormentedEmu/Melaphyre/actions/workflows/linux.yml)

Melaphyre is a 3D game engine with a Unity-style editor. You build scenes from entities and
components, give them behaviour with Lua scripts (or C# plugins), press Play to try them in the editor,
and export a standalone game with one click. Every editor operation is also a command, so scripts, the
command line and AI agents can build games with exactly the tools a person uses.

![Prismfall, the sample game](Projects/Prismfall/Screenshots/12_gameplay_1080p.png)

*Prismfall (`Projects/Prismfall`), a falling-blocks game made entirely through the editor's command
layer.*

![Super Jump, the tutorial platformer](Projects/SuperJump/Screenshots/02_meadow.jpg)

*Super Jump (`Projects/SuperJump`), a 3D platformer written as a tutorial: every script is commented for someone
who opens the engine for the first time.*

## Features

- **Renderer**: Vulkan through NVRHI; physically based materials, image-based lighting from HDRIs
  (with a built-in Poly Haven browser), soft shadows, ambient occlusion, bloom and tonemapping.
- **Editor**: hierarchy, inspector, project browser, console, scene and game views with gizmos,
  undo/redo for everything, play mode, prefabs, glTF import, and one-click export of a standalone game.
- **Gameplay**: entity-component scenes, skeletal animation (glTF skins and clips, animator state
  machines, root motion, GPU skinning), Jolt physics, miniaudio 3D audio, Lua behaviours with
  coroutines, tweens and Inspector properties, C# plugins.
- **Game UI and 2D**: canvases that scale with the screen, anchors and layout groups, images, text,
  buttons, toggles, sliders and scroll views with mouse, keyboard and gamepad navigation, and batched
  sprites from sprite sheets.
- **Multiplayer**: server-authoritative replication over UDP (ENet): networked prefabs and transforms
  with interpolation, ownership, messages from Lua and C#, a player hosting or a dedicated server
  (`--no-graphics --server`, no GPU needed); sample: `Projects/NetArena`.
- **Built to be driven**: more than 100 editor commands, reachable over JSON-RPC, the `melaphyre`
  CLI, an MCP server for AI agents and headless batch files.
- **Tested**: over 700 test cases (unit, integration, GPU with Vulkan validation), an all-features test
  project and the sample games' self-tests run on every change ([CI](Docs/CI.md)).

Windows, Linux and macOS (Apple Silicon) build and pass the test suites on every change. On macOS the
GPU tests skip in CI (the runners have no Vulkan device), so rendering there through MoltenVK and the
editor's window on a Mac display are not verified yet.

## Quick start

You need CMake 3.28+, Python 3.10+, a C++20 compiler (Visual Studio 2022+, GCC 13+ or Clang 17+) and
the Vulkan SDK; [Getting Started](Docs/GettingStarted.md) lists the details per platform.

```sh
python Scripts/build.py      # configure and build (Debug); the first build takes a while
python Scripts/test.py       # every test suite (optional)
```

Then start the editor, `build/<preset>/bin/Debug/Melaphyre-Editor` (`<preset>` is `windows-msvc`,
`linux-gcc` or `linux-clang`), create a project from the **3D Starter** template and press Play. Or run
the sample game:

```sh
build/<preset>/bin/Debug/Melaphyre-Runtime --project Projects/Prismfall/Prismfall.mproj
```

## Documentation

- [Getting Started](Docs/GettingStarted.md): build, open the editor, make your first scene, export a game.
- [Lua scripting API](Docs/ScriptingAPI.md) · [Editor commands](Docs/EditorCommands.md)
- [Architecture](Docs/Architecture.md) · [Designs](Docs/Design/) · [Roadmap](Docs/Roadmap.md) ·
  [Continuous integration](Docs/CI.md)
- [Contributing (for people and AI agents)](AGENTS.md)

## License

Melaphyre is released under the [MIT License](LICENSE). It includes third-party libraries, fonts and
images under their own licences: see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) and
[Melaphyre/vendor/README.md](Melaphyre/vendor/README.md).

## Credits

Melaphyre is inspired by The Cherno's AI created game engine, Basalt, seen in his Youtube videos.
The GameEngineDoc.md was provided by The Cherno and modified slightly by me.
Thanks Cherno!  Visit his channel at [The Cherno](https://www.youtube.com/@TheCherno)
and his original [GameEngineDoc](https://gist.github.com/TheCherno/ccf5d7656c68423b22398d9474c7af5d)
