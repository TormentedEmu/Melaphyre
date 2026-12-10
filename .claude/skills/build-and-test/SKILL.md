---
name: build-and-test
description: Configure, build and test Melaphyre (CMake presets via Scripts/build.py and Scripts/test.py), read failures, and fix common build problems. Use before every commit and whenever code changes.
---

# Build and test Melaphyre

All commands run from the repository root (the folder with `AGENTS.md`). They work from any shell:
on Windows the scripts import the Visual Studio developer environment themselves.

## Build

```sh
python Scripts/build.py                            # Debug (configures on first use)
python Scripts/build.py --config Release           # Debug | Release | Dist
python Scripts/build.py --target Melaphyre-Tests   # a single target (repeatable)
python Scripts/build.py --reconfigure              # re-run CMake (after editing CMakeLists/presets)
python Scripts/build.py --cmake-arg=-DMP_DXC_EXECUTABLE=/path/to/dxc  # "=" is required: the value starts with "-"
python Scripts/build.py --clean                    # delete build/<preset> first (full rebuild, minutes)
python Scripts/build.py --asan                     # AddressSanitizer build in build/<preset>-asan
python Scripts/build.py --keep-going               # build past errors: every compile error in one run (Ninja -k 0)
```

- Output: `build/<preset>/bin/<Config>/` (`windows-msvc` on Windows; `linux-gcc` on Linux, or
  `linux-clang` with `--preset linux-clang`; `macos-clang`, tested in CI). Engine resources are staged
  into `bin/<Config>/Resources/`, editor-only ones into `Resources/Editor/`.
- New source files are picked up automatically (globbing with `CONFIGURE_DEPENDS`).
- Warnings are errors in engine code (`/W4 /WX`, `-Wall -Wextra -Wpedantic -Werror`).
- A first full build compiles every vendored library (Jolt is the slowest): allow ~5 minutes and
  use a long timeout or a background job.

### Linux (and WSL)

Use `python3`. The package list is in AGENTS.md ("Linux"); `dxc` is not an Ubuntu package and is
passed once at configuration (`--cmake-arg=-DMP_DXC_EXECUTABLE=<path>`, or `VULKAN_SDK` / `PATH`).

```sh
python3 Scripts/build.py                                  # linux-gcc Debug
python3 Scripts/test.py --preset linux-clang              # every suite with Clang
python3 Scripts/test.py --config Release
MP_BUILD_ROOT=~/melaphyre-build python3 Scripts/test.py   # build outside the checkout
```

- In WSL with the checkout on a Windows drive (`/mnt/j/...`), set `MP_BUILD_ROOT` to a directory on
  the Linux file system: a full build takes about 6 minutes there and about 40 on the drive mount.
  `Scripts/build.py` and `Scripts/test.py` both honour it; binaries are then in
  `$MP_BUILD_ROOT/<preset>/bin/<Config>/`.
- A Windows drive in WSL is case-insensitive and has no file modes, so it cannot show wrong include
  case or missing execute permissions. Copy the checkout to the Linux file system and build there
  to check those.
- The GPU suites, the smoke tests and the FeatureTest run on Mesa's lavapipe (`llvmpipe` in the
  log) when the machine has no GPU driver; `--windowed` needs a display (WSLg provides one).
- Run git from Windows only when the checkout is on a Windows drive.

## Test

```sh
python Scripts/test.py                          # build Debug + every suite
python Scripts/test.py --no-build               # run without rebuilding
python Scripts/test.py --filter "Scene*"        # doctest test-case wildcard
python Scripts/test.py --config Release
python Scripts/test.py --no-gpu --no-format     # skip GPU suites / the clang-format check
python Scripts/test.py --windowed               # also open windows (windowed app runs, GPU-Window tests)
python Scripts/test.py --list                   # list test cases
```

Suites: doctest unit tests (`Melaphyre-Tests`, without the GPU, DotNet and FeatureTest suites), C# plugin tests
(`--test-suite=DotNet*`: one .NET runtime per process; SKIP when the build has no .NET support, see the
`csharp-plugins` skill), GPU tests
(`--test-suite=GPU*`: one headless Vulkan device with validation and synchronization validation;
reported as SKIP when the machine has no Vulkan device, FAIL when the validation layer is missing
or `MP_GPU_TESTS=require` is set), executable smoke tests (`--headless --frames 5` for the runtime's
`--demo-scene` and the editor with `--vk-validation`; a `Graphics validation: N message(s)` line with N > 0 fails
them; `--windowed` adds windowed `--frames 120` runs), `melaphyre --version`, **FeatureTest**
(`Melaphyre-Runtime --project Projects/FeatureTest/FeatureTest.mproj --test --headless --api-coverage`;
the exit code is the number of failures; `--no-plugins` in builds without .NET), **FeatureTest export**
(`Melaphyre-Tests --test-suite=FeatureTest*`: exports the project and runs the export; SKIP without
.NET support), **Sample games** (`Melaphyre-Runtime --project Projects/Prismfall/Prismfall.mproj --test
--headless --scene Assets/Scenes/SelfTest.scene`, the same for `Projects/SuperJump`, `Projects/AnimationDemo`,
`Projects/UIDemo` and `Projects/EffectsDemo`: the in-game self-tests of the games made with the editor's tools; exit code =
failures; then `Melaphyre-Tests --test-suite=SampleGames*`, which runs `Projects/NetArena`'s server and
client self-test as two processes on a reserved port), and the format check. CTest has the same entries
(`FeatureTest`, `FeatureTest export`, `Sample games: Prismfall`, `Sample games: SuperJump`, `Sample games: AnimationDemo`,
`Sample games: UIDemo`, `Sample games: EffectsDemo`, `Sample games: NetArena`). The unit run excludes the `GPU`, `DotNet`,
`FeatureTest` and `SampleGames` suites (each has its own entry).
The unit tests include the `Runtime` and `Export` suites, which start `Melaphyre-Runtime` as a process
(Melaphyre-Tests depends on it, so building the tests builds the runtime).
The `renderer` skill covers writing GPU tests and reading validation messages; the
`runtime-and-export` skill covers runtime runs, exports and the FeatureTest.

Run the test executable directly for doctest's full options:

```sh
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-suite=Serialization --success
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-case="Scene: duplicate*" -d   # with durations
```

Opt-in tests are marked `doctest::skip()`; run them with `--no-skip` (for example the GLFW window
test, which needs a display, the generator of the Lua API files, and `--test-suite=GPU-Window
--no-skip` for the swapchain test). Runs that exclude the GPU suite (`--test-suite-exclude=GPU*`,
other `--test-suite` filters, listing) never create a GPU device. CTest registers the GPU suite as
one entry, `GPU tests`.

The Lua API tests (`Melaphyre-Tests/Lua/**/*.test.lua`) run inside the unit tests, one subcase per
file, and report failures at the Lua file and line:

```sh
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-case="Scripting: Lua API tests" --subcase="Math/Vec3.test.lua"
build/windows-msvc/bin/Debug/Melaphyre-Tests --no-skip --test-case="Scripting: write the generated Lua API files"
```

A failing FeatureTest prints `FAIL <suite> > <test>: <file>:<line>: <message>` lines and a summary
`Test run finished: N failure(s) (reported by the game: ..., engine errors: ..., unused API: ...)`;
engine errors are the `Core: ...` error lines above it, unused API members are listed after
`API coverage:`.

```sh
build/windows-msvc/bin/Debug/Melaphyre-Runtime --project Projects/FeatureTest/FeatureTest.mproj --test --headless --api-coverage
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-suite=Runtime,Export      # the player and the exporter
```

## AddressSanitizer (opt-in)

```sh
python Scripts/build.py --asan                     # configure build/<preset>-asan with MP_ENABLE_ASAN=ON, build Debug
python Scripts/test.py --asan                      # build it and run every suite against it
python Scripts/test.py --asan --no-build --filter "Font*"
build/windows-msvc-asan/bin/Debug/Melaphyre-Tests --test-case="exact name"   # one case under ASan
```

- `MP_ENABLE_ASAN` (`cmake/MelaphyreSanitizers.cmake`) instruments every target, vendored code included
  (MSVC needs matching STL container annotations across libraries). MSVC: `/fsanitize=address`, `/RTC1`
  and incremental linking removed, `clang_rt.asan*_dynamic-x86_64.dll` copied next to the executables
  (target `Melaphyre-AsanRuntime`; install the Visual Studio component "C++ AddressSanitizer").
  GCC/Clang: `-fsanitize=address -fno-omit-frame-pointer` (written for Linux/macOS, not yet run there).
- The ASan build lives in its own directory, so it never disturbs the normal build; the first build
  compiles everything (about as long as a clean build). Programs run several times slower.
- Every suite runs under ASan on Windows: unit, C# plugins (the .NET host works under ASan), GPU (the
  driver is not instrumented, validation stays clean), smoke, FeatureTest and its export (the export
  copies the ASan runtime DLLs with the other shared libraries). `test.py --asan` is not part of the
  default run; run it after memory-sensitive changes (parsers, importers, interop, containers).
- A report ends the process (`==PID==ERROR: AddressSanitizer: <kind>` plus a stack and `SUMMARY:`);
  doctest's summary is then missing. Run the reported case alone, fix the cause, and add a regression
  test that runs in the normal build too. MSVC's ASan reports no leaks (`detect_leaks` is Linux/macOS).

## Formatting

```sh
python Scripts/format.py --check      # what test.py runs
python Scripts/format.py --fix        # rewrite files in place
python Scripts/format.py --changed    # only files changed versus main (plus untracked)
```

clang-format 19 or newer is required (`.clang-format` uses `KeepEmptyLines`); the sources are formatted
with 22.1.3 (`pip install clang-format==22.1.3`, the version CI pins). Other versions may wrap a few
constructs differently.

## Continuous integration

`.github/workflows/` runs the same scripts on GitHub Actions; `Docs/CI.md` has the triggers, pins and
costs.

| Workflow | When | Command |
|----------|------|---------|
| `linux.yml` (GCC Debug) | every push to `main`, every pull request (not documentation-only ones) | `build.py` with ccache and `CMAKE_DISABLE_PRECOMPILE_HEADERS=ON`, then `test.py --no-build` with `MP_GPU_TESTS=require` (GPU suites on lavapipe) |
| `windows.yml` (MSVC Debug) | every push to `main`, every pull request, weekly, by hand | `build.py`, then `test.py --no-build --no-format` (GPU suites skip: no device) |
| `macos.yml` (Apple Clang Debug) | every push to `main`, every pull request, weekly, by hand | `build.py --keep-going`, then `test.py --no-build --no-format` (GPU suites skip: no device) |

```sh
gh workflow run windows.yml --ref feature/<topic>    # start one by hand (or macos.yml, linux.yml)
gh run watch                                        # follow it
gh run view --log-failed                            # the failing steps' output
```

- A failing run reproduces with the same command locally. Each run's job summary holds the
  `=== Summary ===` block of `test.py`.
- dxc is Microsoft's release `v1.9.2609` (Linux, Windows; checksum-pinned, passed as
  `MP_DXC_EXECUTABLE`) and the LunarG SDK's on macOS; .NET is SDK 10 (`actions/setup-dotnet`).
- Changing what the build or tests need (packages, tools, flags, suites) means changing the workflows
  and `Docs/CI.md` in the same commit.

## Reading failures

- Compiler errors: `python Scripts/build.py 2>&1 | grep -E "error|warning C"` shows only the
  diagnostics. MSVC prints the first error of a template instantiation chain last; look for the
  `.cpp(line)` of our own file in the "see reference to" notes.
- doctest prints `file(line): ERROR: CHECK(...) is NOT correct!` plus `values:`. Re-run one case
  with `--test-case="exact name"`.
- Logs: tests log only into the in-memory buffer; the editor and runtime log to the console (not
  Dist) and to `%LOCALAPPDATA%/Melaphyre/Logs/<App>.log` (Windows), `$XDG_STATE_HOME/Melaphyre/Logs`
  or `~/.local/state/Melaphyre/Logs` (Linux), `~/Library/Logs/Melaphyre` (macOS); `--log-file <path>`
  picks the file.
- Build identity: every build refreshes `build/<preset>/generated/<Config>/Melaphyre/Core/BuildIdentity.h`
  (version + digest of the committed engine sources + digest of uncommitted engine changes; commits that
  change nothing in them keep it); `Melaphyre-Runtime --version` prints it. An export refuses a runtime whose identity differs from the editor's: rebuild the stale one
  (`python Scripts/build.py --config Dist --target Melaphyre-Runtime`, or the editor).

## Common problems

| Symptom | Cause | Fix |
|---------|-------|-----|
| `error C2027: use of undefined type 'Melaphyre::Entity'` | default argument or inline body taking `Entity` in `Scene.h`/`SceneSystem.h` | overloads / out-of-line definitions |
| doctest `Expression Too Complex` | `CHECK(a || b)` | compute a `bool` first |
| `cl` not found when running CMake by hand | no VS developer environment | use `Scripts/build.py`, or a "Developer PowerShell" |
| Linker errors for platform functions | a declaration in `Core/Platform.h` or `Core/FileSystem.h` without an implementation for this OS | implement it in `src/Platform/Windows` and `src/Platform/Posix` |
| Format check fails after a refactor | layout drift | `python Scripts/format.py --fix`, then review the diff |
| FeatureTest: `unused API: N` after adding a binding | no FeatureTest suite uses the new member | add a check to `Projects/FeatureTest/Assets/Scripts/FeatureTest/Suites/*.lua` |
| FeatureTest: `engine errors: N` but every test passed | something the engine logged at error level (a fault in `OnDestroy`, a failed import, a validation message) | read the `Core:` error lines; error-path checks must raise Lua errors, not log |
| CMake: "dxc ... was not found" | no Vulkan SDK, or `VULKAN_SDK` not set (Linux: Ubuntu has no dxc package) | install the Vulkan SDK, or `--cmake-arg=-DMP_DXC_EXECUTABLE=<path>` |
| Linux: `fatal error: GL/gl.h: No such file` | a target includes `glfw3.h` without `GLFW_INCLUDE_NONE` | define it (the engine is Vulkan-only) |
| Linux: `undefined reference` to a symbol of a static library that is linked | GNU ld needs a library after its users | state the dependency with `target_link_libraries` |
| Linux: "C# plugins disabled (no .NET host pack ...)" | the SDK has no `Microsoft.NETCore.App.Host.*` pack for this architecture | install the SDK's apphost pack (`dotnet-apphost-pack-10.0` on Ubuntu) |
| Linux: `'join' is not a member of 'fmt'` | a file uses fmt without `Core/Log.h` | include `<spdlog/fmt/ranges.h>` |
| A run ends with "Assertion failed: ..." on stderr and exit code 3 | an `assert()` in ImGui or NVRHI (reported instead of a dialog) | the file/line names the broken precondition; fix the caller |
| `ERROR: AddressSanitizer: ...` and no doctest summary (`--asan` runs) | a memory error in the reported stack | run that test case alone in `build/<preset>-asan`, fix it, add a regression test |
| LNK2038 "mismatch detected for 'annotate_vector'" in an ASan build | a library compiled without `/fsanitize=address` linked in | build it as part of this project (`MelaphyreSanitizers` instruments every target) |
| GPU tests fail with "validation messages: N (expected 0)" | a Vulkan or NVRHI validation message in that test | read the printed messages; the `renderer` skill lists the common ones |
| "[GPU] FAILED: ... (ValidationLayerMissing)" | the Khronos validation layer is not installed | install the Vulkan SDK (or set `VK_LAYER_PATH`) |
