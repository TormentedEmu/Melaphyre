---
name: runtime-and-export
description: Run Melaphyre games with the game player (Melaphyre-Runtime) - exported games, projects with --project, headless verification, --test runs whose exit code is the failure count, API coverage - export standalone games with GameExporter (and its build.export JSON glue), and maintain Projects/FeatureTest, the all-features project with in-game Lua tests. Use when changing Melaphyre-Runtime, Melaphyre-Editor/src/Export or the FeatureTest, when a FeatureTest or export test fails, or when a new component or Lua binding needs FeatureTest coverage.
---

# Runtime, export and the FeatureTest

Contract: `Docs/Architecture.md` §4.16 (runtime and export) and §6 (FeatureTest). Export safety rules:
`Docs/Design/RemoteControl.md` §5.14.

## Run a game

```sh
B=build/windows-msvc/bin/Debug
$B/Melaphyre-Runtime                                   # the exported game in <exe dir>/Game
$B/Melaphyre-Runtime --project path/to/Game.mproj      # a source project (editor asset mode, plugins built)
$B/Melaphyre-Runtime --project ... --scene Assets/Scenes/Level2.scene
$B/Melaphyre-Runtime --project ... --headless --frames 120      # verification: exit 0 or non-zero
$B/Melaphyre-Runtime --project ... --test --headless [--timeout-frames N] [--api-coverage] [--no-plugins]
$B/Melaphyre-Runtime --demo-scene                     # the renderer's demo scene, no game
$B/Melaphyre-Runtime --project ... --physics-threads 0      # Jolt workers (0: main thread only, max 64)
$B/Melaphyre-Runtime --project ... --no-graphics           # dedicated server: no GPU device, no rendering (implies --headless)
$B/Melaphyre-Runtime --project ... --headless --frame-rate 30   # cap (0: none); default Player.HeadlessFrameRate (60)
$B/Melaphyre-Runtime --project ... --no-graphics --server [--port 7777]            # dedicated server in every scene
$B/Melaphyre-Runtime --project ... --no-graphics --connect 127.0.0.1:7777 --quit-on-disconnect   # a headless client
$B/Melaphyre-Runtime --version                        # build identity, one JSON line
$B/Melaphyre-Runtime ... --headless --frames 300 --verify-report report.json --log-file game.log
```

| Exit code | Meaning |
|-----------|---------|
| 0 | clean run |
| `Application.Quit(n)` | the game's code (0–255) |
| ≥ 1 | engine errors (`Core:` error lines: script faults, imports, validation), runtime failures (start scene missing), unused API with `--api-coverage` |
| 1 | the game cannot start (no `Game/`, no project, engine start failed) |
| 2 | bad command line |
| `--test` | reported failures + engine errors + runtime failures + unused API + 1 if the game never quit; capped at 255 |

- `--test` gives every frame the project's fixed timestep (`ApplicationSpecification::FixedFrameTime`),
  seeds `math.random` with 1, puts `Prefs` in a temporary file and runs as fast as possible: scripts'
  `Application.targetFrameRate` and the project's `HeadlessFrameRate` are ignored, only `--frame-rate N`
  paces it (tests of networked games, which need real time between frames).
- Frame pacing outside test runs: a script's `Application.targetFrameRate` wins, else `--frame-rate`,
  else `Player.HeadlessFrameRate` in headless runs (default 60, 0 = none), else none (VSync). Export
  verification passes `--frame-rate 0`. Physics keeps its `FixedTimestep` at any frame rate (at most 8
  steps per frame).
- Network roles (`--server`, `--host`, `--connect ADDRESS[:PORT]`, `--port N`) start in every scene the
  run starts; a role that cannot start (port in use) ends the run with code 1. `--quit-on-disconnect`
  ends a client's run when its connection ends (exit 0 when the server closed it). Two processes in a test: reserve a loopback port (`Tests::ReserveLoopbackPort`), run
  both with `--test --no-graphics --frame-rate 60` on threads (`Process::Run`, doctest checks on the
  main thread), and prepare the project's `.meta` files with one run first (`RuntimeTests.cpp`, "two
  processes"). The `networking` skill has the rest.
- `--no-graphics` (dedicated servers) never creates a GPU device, even when the machine has one: the
  engine logs `graphics: disabled` (a machine without a GPU logs `off`), the runtime `no graphics`.
  It cannot be combined with `--demo-scene` or `--vk-validation` (exit 2).
- `Debug.LogError`/C# `Log.Error` never fail a run: games count their failures and pass them to
  `Application.Quit`. The summary line is `Test run finished: N failure(s) (reported by the game: ...)`.
- Headless runs render offscreen when a GPU exists and run without graphics otherwise; Vulkan loader
  errors ("Found no drivers!") are warnings, so no-GPU machines pass.
- The log also goes to `<user log directory>/<executable name>.log` (the game's name once exported):
  Windows `%LOCALAPPDATA%\Melaphyre\Logs\`, Linux `$XDG_STATE_HOME/Melaphyre/Logs/` (default
  `~/.local/state/Melaphyre/Logs/`), macOS `~/Library/Logs/Melaphyre/`; earlier runs are kept as
  `<name>.1.log`, ... `--log-file <path>` writes that file instead (emptied first; an unwritable path
  exits 2). Dist builds print nothing to the console: their log file is the only output.
- `--version` prints `{"product","version","commit","dirty","identity","configuration"}` on one line
  (no log, no files). The identity (`GetBuildInfo().Identity`, Architecture §3) is
  `<version>+<sources12>[.dirty.<digest12>]` (a digest of the engine folders' contents: commits that
  change nothing in them keep it), or `<version>+unknown` when git was unavailable at build time; the
  editor's must equal the runtime's for an export.
- `--verify-report <path>` writes `Engine/VerificationReport.h`'s JSON when the run ends: build, game,
  start scene (reference, loaded, name), frames run, requested frames, script faults, engine errors,
  runtime failures, validation, quit, exit code. Missing report = the run proved nothing.

Code: `Melaphyre-Runtime/src/RuntimeApp.cpp` (command line, game location, specifications) and
`RuntimeLayer.cpp` (scene lifecycle, host services, rendering, error counting, exit code). Host
services: quit (closes after the frame), screen size (window size, render size headless), cursor
(window cursor modes), `Scene.Load` (parsed in the call, swapped after the update), target frame rate
(`FrameLimiter` + `Platform::SleepUntil`), `ResetHostRequests` in `OnDetach`. The scene stops in
`OnDetach`, so faults in `OnDestroy` count (ApplicationMain reads the exit code after
`DetachAllLayers()`).

Tests: `Melaphyre-Tests/src/Runtime/RuntimeTests.cpp` runs the player as a process on projects made
with `TestGameProject` (`Runtime/GameTestUtils.h`); add a case for every new flag or host behaviour.

## Export a game

```cpp
ExportOptions options;
options.OutputDirectory = "D:/Builds/SpaceRocks";         // outside the project; empty, missing or an earlier export
options.Configuration = ExportConfiguration::Dist;        // FindRuntimeDirectory: build/<preset>/bin/Dist
options.Assets = &editorAssetManager;                     // optional: the open asset database
ExportFailure failure;
Result<ExportReport> report = GameExporter::Export(*Project::GetActive(), options, &failure);
// report->Verification: Passed, Problems, Report (the game's VerificationReport), Run.ExitCode,
// Run.Log (the game's log file), Run.Output (stdout/stderr); failure.Kind/Step/Hint on errors
```

- The output gets `<Game>[.exe]`, shared libraries, `Resources/` (never `Resources/Editor`), `DotNet/`
  (only with plugins), `Game/` (project file, `Assets.mpak`, plugins built in Release) and the
  `.melaphyre-export` marker, written first. `Clean` empties only marked folders.
- `Game/Assets.mpak` (`Docs/Design/AssetPipeline.md` §5) holds `AssetRegistry.yaml`, `Cooked/<handle>.mpa`
  import artifacts and the asset folder's files (no `.meta`, no sources of fully cooked files). Inspect one
  with `PackageArchive::Open(...)->GetEntries()`; tests that read exported data mount it
  (`VirtualFileSystem::Mount(game, archive)`) or read entries directly. Game code that reads files must
  use `VirtualFileSystem` (never `FileSystem`/`std::ifstream`), or it works only from source projects.
- The runtime must have the editor's build identity (`GameExporter::QueryRuntimeBuild` runs `--version`):
  otherwise BuildFailed in the "validate" step, before anything is written, naming both identities
  and `GameExporter::GetRebuildCommand(configuration)` ("python Scripts/build.py --config Dist
  --target Melaphyre-Runtime"); if the *editor* is the stale one, rebuild and restart it instead.
- Verification runs `<game> --headless --frames N --verify-report <tmp> --log-file <tmp>` and passes
  only with exit code 0 and a complete report: same identity and game, start scene loaded, N frames
  run (a game that calls `Application.Quit` earlier fails), no script faults, engine errors, runtime
  failures or validation messages. `Verification->Problems` says what was wrong.
- `build.export` (registered by the command layer): `ExportJson::ParameterSchema()`,
  `ExportJson::ParseOptions(params)`, then `GameExporter::Export`, then `ExportJson::Report(report)`;
  errors are named by `ExportErrorKindToString(failure.Kind)` with `ExportJson::FailureData`, a failed
  verification is `BuildVerificationFailed` with `ExportJson::VerificationData`.
- `bundleDotNet` ships the .NET runtime with the plugins (`DotNet/Runtime`, `DotNetHost::FindHostFxr`); the
  FeatureTest export test uses it. `report.assets` (`largest`, `byType`) shows what takes the archive's space.
- `GameExporter::RunGame(executable, args, GameRunOptions)` runs an exported game (verification,
  `build.run`): `Output` is what it printed, `Log` its log file (`CaptureLog` adds `--log-file`
  unless the arguments name one; exports whose marker has no `Identity` predate it and run without).
- Tests: `Melaphyre-Tests/src/Export/GameExportTests.cpp` (a stand-in engine build — a copy of the real
  runtime — for the layout and the refusals; the real runtime end to end). Runtimes that lie are the
  test executable itself: with `MELAPHYRE_TEST_FAKE_RUNTIME` set (`ScopedEnvironmentVariable`,
  `TestUtils.h`) it answers `--version` with this build's identity (`current`, and exits 0 for game
  runs without a report), another identity (`other`) or "unknown option" (`old`). Never weaken the
  folder checks: they guard user data.

## The FeatureTest (`Projects/FeatureTest`)

- `Assets/Scenes/FeatureTest.scene` holds every user-facing component; the "every registered
  user-facing component appears in the scene" test fails for a new component until an entity uses it.
  Script entries in the scene use `Script: !asset Assets/Scripts/...` (plain paths stay strings).
- The `Test Runner` entity's `Runner.lua` requires the modules listed in its `suites` property; each
  suite registers tests with `Scripts.FeatureTest.Harness` (`describe`, `it`, `beforeEach`, `afterEach`,
  `expect` with `toBe`, `toEqual`, `toBeNear`, `toBeNil`, `toBeTruthy`, `toBeFalsy`, `toHaveType`,
  `toFail(fragment)`). Tests run one after the other in the runner's coroutine: wait with
  `Coroutine.WaitForFrames(n)` (one fixed step per frame in `--test`), `WaitForSeconds`, `WaitUntil`.
  Coroutines resume after `OnUpdate` and before `OnLateUpdate`.
- After its suites the first scene `Scene.Load`s `FeatureTestLoaded.scene` (counts travel in `Prefs`);
  its `SceneLoad` suite runs, then the runner quits with the failure count.
- A new Lua binding: add a check to the matching suite (`Suites/*.lua`), or `--api-coverage` reports it
  as unused. Error paths: only raised Lua errors (`toFail`); faults, broken assets or anything the
  engine logs at error level fail the run. Build far from the authored scene (x ≥ 100 in `Physics.lua`)
  and destroy what a test made in `afterEach`.
- `Plugins/FeatureTestPlugin` provides `FeatureTest.*` functions for `Suites/Plugins.lua`; without .NET
  (or with `--no-plugins`) those checks are skipped, while a plugin that fails to build or load is an
  engine error.
- Sample games (`Projects/Prismfall`, `Projects/SuperJump`, `Projects/AnimationDemo`, `Projects/UIDemo`, `Projects/EffectsDemo`,
  `Projects/GameplayDemo`):
  `Scripts/test.py`'s "Sample games"
  suite and the CTest entries `Sample games: <name>` run their self-tests (`--test --headless --scene
  Assets/Scenes/SelfTest.scene`);
  add a game to `SAMPLE_GAMES` in `Scripts/test.py` and to `Melaphyre-Tests/CMakeLists.txt`.
- Runs: suites "FeatureTest" (the runtime on the project) and "FeatureTest export" (Melaphyre-Tests
  `--test-suite=FeatureTest*`: export, verify, `--test --api-coverage` on the export) in
  `Scripts/test.py` and CTest. Watch it: run the project without `--headless`.
