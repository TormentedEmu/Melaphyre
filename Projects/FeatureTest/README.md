# FeatureTest

The all-features test project (Docs/Architecture.md §6): `Assets/Scenes/FeatureTest.scene` uses every
user-facing component (a unit test enforces it), and the Lua suites in `Assets/Scripts/FeatureTest/Suites`
exercise the whole scripting API in the running game, including `Plugins.Call` into the C# plugin in
`Plugins/FeatureTestPlugin`. The first scene loads `FeatureTestLoaded.scene` after its suites; the second
reports the totals and quits with the number of failures.

```sh
build/windows-msvc/bin/Debug/Melaphyre-Runtime --project Projects/FeatureTest/FeatureTest.mproj --test --headless --api-coverage
build/windows-msvc/bin/Debug/Melaphyre-Runtime --project Projects/FeatureTest/FeatureTest.mproj   # watch it in a window
```

`Scripts/test.py` runs it (suite "FeatureTest") and exports it and runs the export (suite "FeatureTest
export"). Add a test to the matching suite (or a new suite module listed in the Test Runner's `suites`)
whenever the Lua API grows; `--api-coverage` fails for any member no suite uses.

## Third-party files

| File | Source | License |
|------|--------|---------|
| `Assets/Models/Box.glb` | [KhronosGroup/glTF-Sample-Assets](https://github.com/KhronosGroup/glTF-Sample-Assets) `Models/Box` (copied from `Melaphyre-Tests/Assets/glTF/Box`) | CC-BY-4.0, © 2017 Cesium |
| `Assets/Audio/Tone.ogg` | Synthesized 440 Hz sine (copied from `Melaphyre-Tests/Assets/Audio`) | CC0-1.0 |
| `Assets/Audio/Blip.wav`, `Assets/Textures/Checker.png` | Generated for this project | CC0-1.0 |
