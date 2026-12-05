---
name: build-and-test
description: Configure, build and test Melaphyre (CMake presets via Scripts/build.py and Scripts/test.py), read failures, and fix common build problems. Use before every commit and whenever code changes.
---

# Build and test Melaphyre

All commands run from the repository root (`J:/MyGameEngine`). They work from any shell: on
Windows the scripts import the Visual Studio developer environment themselves.

## Build

```sh
python Scripts/build.py                            # Debug (configures on first use)
python Scripts/build.py --config Release           # Debug | Release | Dist
python Scripts/build.py --target Melaphyre-Tests   # a single target (repeatable)
python Scripts/build.py --reconfigure              # re-run CMake (after editing CMakeLists/presets)
python Scripts/build.py --cmake-arg -DMP_ENABLE_PROFILING=ON
python Scripts/build.py --clean                    # delete build/<preset> first (full rebuild, minutes)
```

- Output: `build/<preset>/bin/<Config>/` (`windows-msvc` on Windows). Engine resources are staged
  into `bin/<Config>/Resources/`, editor-only ones into `Resources/Editor/`.
- New source files are picked up automatically (globbing with `CONFIGURE_DEPENDS`).
- Warnings are errors in engine code (`/W4 /WX`, `-Wall -Wextra -Wpedantic -Werror`).
- A first full build compiles every vendored library (Jolt is the slowest): allow ~5 minutes and
  use a long timeout or a background job.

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

Suites: doctest unit tests (`Melaphyre-Tests`, without the GPU and DotNet suites), C# plugin tests
(`--test-suite=DotNet*`: one .NET runtime per process; SKIP when the build has no .NET support, see the
`csharp-plugins` skill), GPU tests
(`--test-suite=GPU*`: one headless Vulkan device with validation and synchronization validation;
reported as SKIP when the machine has no Vulkan device, FAIL when the validation layer is missing
or `MP_GPU_TESTS=require` is set), executable smoke tests (`--headless --frames 5` for the runtime's
`--demo-scene` and the editor with `--vk-validation`; a `Graphics validation: N message(s)` line with N > 0 fails
them; `--windowed` adds windowed `--frames 120` runs), `melaphyre --version`, and the format check.
Later phases add Lua API tests and the FeatureTest project to `SUITES` in `Scripts/test.py`.
The `renderer` skill covers writing GPU tests and reading validation messages.

Run the test executable directly for doctest's full options:

```sh
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-suite=Serialization --success
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-case="Scene: duplicate*" -d   # with durations
```

Opt-in tests are marked `doctest::skip()`; run them with `--no-skip` (for example the GLFW window
test, which needs a display, and `--test-suite=GPU-Window --no-skip` for the swapchain test).
Runs that exclude the GPU suite (`--test-suite-exclude=GPU*`, other `--test-suite` filters,
listing) never create a GPU device. CTest registers the GPU suite as one entry, `GPU tests`.
test, which needs a display, or the generator of the Lua API files).

The Lua API tests (`Melaphyre-Tests/Lua/**/*.test.lua`) run inside the unit tests, one subcase per
file, and report failures at the Lua file and line:

```sh
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-case="Scripting: Lua API tests" --subcase="Math/Vec3.test.lua"
build/windows-msvc/bin/Debug/Melaphyre-Tests --no-skip --test-case="Scripting: write the generated Lua API files"
```

## Formatting

```sh
python Scripts/format.py --check      # what test.py runs
python Scripts/format.py --fix        # rewrite files in place
python Scripts/format.py --changed    # only files changed versus main (plus untracked)
```

## Reading failures

- Compiler errors: `python Scripts/build.py 2>&1 | grep -E "error|warning C"` shows only the
  diagnostics. MSVC prints the first error of a template instantiation chain last; look for the
  `.cpp(line)` of our own file in the "see reference to" notes.
- doctest prints `file(line): ERROR: CHECK(...) is NOT correct!` plus `values:`. Re-run one case
  with `--test-case="exact name"`.
- Logs: tests log only into the in-memory buffer; the editor and runtime log to the console and to
  `%LOCALAPPDATA%/Melaphyre/Logs/<App>.log` (Windows), `~/.local/state/Melaphyre/Logs` (Linux),
  `~/Library/Logs/Melaphyre` (macOS).

## Common problems

| Symptom | Cause | Fix |
|---------|-------|-----|
| `error C2027: use of undefined type 'Melaphyre::Entity'` | default argument or inline body taking `Entity` in `Scene.h`/`SceneSystem.h` | overloads / out-of-line definitions |
| doctest `Expression Too Complex` | `CHECK(a || b)` | compute a `bool` first |
| `cl` not found when running CMake by hand | no VS developer environment | use `Scripts/build.py`, or a "Developer PowerShell" |
| Linker errors for platform functions | a declaration in `Core/Platform.h` or `Core/FileSystem.h` without an implementation for this OS | implement it in `src/Platform/Windows` and `src/Platform/Posix` |
| Format check fails after a refactor | layout drift | `python Scripts/format.py --fix`, then review the diff |
| CMake: "dxc ... was not found" | no Vulkan SDK, or `VULKAN_SDK` not set | install the Vulkan SDK, or `--cmake-arg -DMP_DXC_EXECUTABLE=<path>` |
| A run ends with "Assertion failed: ..." on stderr and exit code 3 | an `assert()` in ImGui or NVRHI (reported instead of a dialog) | the file/line names the broken precondition; fix the caller |
| GPU tests fail with "validation messages: N (expected 0)" | a Vulkan or NVRHI validation message in that test | read the printed messages; the `renderer` skill lists the common ones |
| "[GPU] FAILED: ... (ValidationLayerMissing)" | the Khronos validation layer is not installed | install the Vulkan SDK (or set `VK_LAYER_PATH`) |
