# AGENTS.md — Melaphyre

Melaphyre is a production-grade, Unity-style 3D game engine (C++20, CMake, Vulkan via NVRHI,
GLFW, glm, EnTT, Jolt, miniaudio, Lua/sol2, C# plugins). This file holds the working rules for
every human and AI developer. Read it fully before changing anything.

- Requirements: [`GameEngineDoc.md`](GameEngineDoc.md)
- Architecture (the contract): [`Docs/Architecture.md`](Docs/Architecture.md)
- Status and phases: [`Docs/Roadmap.md`](Docs/Roadmap.md)
- Third-party code: [`Melaphyre/vendor/README.md`](Melaphyre/vendor/README.md),
  [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md); the engine's licence: [`LICENSE`](LICENSE) (MIT)
- For people new to the engine: [`Docs/GettingStarted.md`](Docs/GettingStarted.md); continuous
  integration: [`Docs/CI.md`](Docs/CI.md)

## Hard rules

1. **Work only inside this repository** (the folder that holds this file). Do not read, copy or use
   other code on this computer as a reference. Upstream documentation on the internet is fine.
2. **Work autonomously.** Ask the user only when a decision is genuinely theirs to make.
3. **Testing comes first.** Every change ships with unit tests; every bug fix with a regression
   test. Tests must pass before a commit.
4. **Review before every commit.** Run the checklist below over the whole diff, fix what it
   finds, and only then commit and push.
5. **Production quality.** No hacks, no shortcuts, no dead or commented-out code, no
   `TODO` without an entry under *Known gaps* in `Docs/Roadmap.md`.
6. **Never** run `git clean -x` at the repository root: it deletes `Remote/` (the local remote
   you push to) and `.worktrees/`. Never force-push `main`. Never commit build output.

## Build and test

Prerequisites: CMake ≥ 3.28, Python ≥ 3.10, a C++20 compiler (MSVC 2022+/GCC 13+/Clang 17+),
the Vulkan SDK (dxc, validation layers). Optional: .NET SDK 10+ (C# plugins).

```sh
python Scripts/build.py                          # configure (first time) + build Debug
python Scripts/build.py --config Release         # Debug | Release | Dist
python Scripts/build.py --target Melaphyre-Tests # one target
python Scripts/test.py                           # build + unit tests + executable smoke tests + format check
python Scripts/test.py --no-build --filter "Scene*"   # doctest test-case filter
python Scripts/format.py --check                 # clang-format check (--fix rewrites, --changed = vs main)
python Scripts/test.py --asan                    # AddressSanitizer build (build/<preset>-asan) + every suite
```

**AddressSanitizer** (`MP_ENABLE_ASAN`, opt-in): `python Scripts/test.py --asan` builds a separate
`build/<preset>-asan` (every target instrumented, vendored code included) and runs all suites against
it; on Windows every suite, .NET and GPU included, runs under it. Run it after changes to parsers,
importers, interop or container-heavy code. A report aborts the process with
`ERROR: AddressSanitizer: ...`; fix the cause and add a regression test that runs in the normal build.

Binaries land in `build/<preset>/bin/<Config>/` (`Melaphyre-Editor`, `Melaphyre-Runtime`,
`melaphyre` CLI, `Melaphyre-Tests`). On Windows the scripts import the Visual Studio developer
environment (found with `vswhere`, including Preview/Insiders installs) and use VS's bundled Ninja,
so they work from any shell. The test executable also accepts doctest options directly
(`Melaphyre-Tests --test-suite=Scene --success`). The `build-and-test` skill has the details and
common failures.

### Linux

Verified on Ubuntu 26.04 (WSL 2) with GCC 15 and Clang 21 (macOS: see Continuous integration). Packages:

```sh
sudo apt-get install g++ clang clang-format cmake ninja-build python3 pkg-config \
    libwayland-dev libxkbcommon-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev \
    libvulkan1 vulkan-validationlayers mesa-vulkan-drivers dotnet-sdk-10.0
```

- GLFW builds its X11 and Wayland backends, hence both sets of headers (`libwayland-dev` brings
  `wayland-scanner`). `mesa-vulkan-drivers` is lavapipe, a software Vulkan 1.4 device that meets the
  engine's requirements: the GPU suites run on machines without a GPU. `dotnet-sdk-10.0` is optional
  (C# plugins); `clang` only for the `linux-clang` preset.
- **dxc is not packaged by Ubuntu.** Take it from the LunarG Vulkan SDK tarball (`source setup-env.sh`
  sets `VULKAN_SDK`) or Microsoft's DirectXShaderCompiler release, and either put it on `PATH` or
  configure once with `python3 Scripts/build.py --cmake-arg=-DMP_DXC_EXECUTABLE=/path/to/bin/dxc`.
- `python3 Scripts/build.py` picks `linux-gcc` when `g++` exists, else `linux-clang`; choose with
  `--preset linux-clang` (also for `Scripts/test.py`). Output: `build/<preset>/bin/<Config>/`.
- `MP_BUILD_ROOT=<directory>` puts the build directories of every preset there instead of `build/`.
  Use it when the checkout is on a slow or foreign file system: in WSL a build on `/mnt/<drive>`
  takes about seven times as long as one on the Linux file system
  (`MP_BUILD_ROOT=~/melaphyre-build python3 Scripts/test.py`).
- WSL's Windows drives are case-insensitive and report every file as executable: wrong include case
  and missing permissions go unnoticed there. Before a release, build a copy of the checkout on the
  Linux file system (`rsync -r --exclude=/build --exclude=/.git ...`).
- Run git on one side only (Windows here): from WSL every file on a Windows drive looks changed
  (file modes).
- The format check needs clang-format 19 or newer (`.clang-format` uses `KeepEmptyLines`); Ubuntu
  24.04 ships 18. `pip install clang-format==22.1.3` gives the version the sources are formatted with
  (the one CI pins).

### Continuous integration

GitHub Actions run the same scripts (`.github/workflows/`; triggers, pins and costs in
[`Docs/CI.md`](Docs/CI.md)):

- **Linux** (`ubuntu-latest`, GCC Debug, every suite; GPU suites on lavapipe with
  `MP_GPU_TESTS=require`, ccache) runs on every push to `main` and on every pull request, except
  documentation-only changes.
- **Windows** (MSVC, about 11 minutes) and **macOS** (Apple Clang on Apple Silicon, about 15 minutes)
  run like Linux on every push to `main` and pull request, plus weekly; their GPU suites skip (no
  Vulkan device on the runners). Start one by hand with `gh workflow run macos.yml --ref <branch>`.
  The repository is public, so GitHub's hosted runners cost nothing.
- A red run reproduces locally with `python Scripts/build.py` / `python Scripts/test.py`. When the
  build or the tests start to need something new (a package, a tool version, a suite, a flag), update
  the workflows and `Docs/CI.md` in the same commit, and keep the dxc and clang-format pins at the
  versions the code is verified with.

## Code style (TheCherno/Hazel)

`.clang-format` encodes the mechanical parts; `python Scripts/format.py --check` must pass.
The rest is by convention:

| Item | Convention | Example |
|------|-----------|---------|
| Files | PascalCase, one main type per file, `#pragma once` | `SceneRenderer.h` |
| Namespace | `Melaphyre`, body indented, blank line after `{` and before `}`, no closing comment | see below |
| Types, functions, methods | PascalCase | `class AssetManager`, `void OnUpdate(Timestep ts)` |
| Member variables | `m_` + PascalCase | `m_ViewportSize` |
| Static members / file statics | `s_` + PascalCase | `s_Instance`, `static RendererData s_Data;` |
| Public struct fields (components, specs) | PascalCase, no prefix | `Translation`, `FieldOfView` |
| Locals and parameters | camelCase | `float deltaTime`, `const Ref<Scene>& scene` |
| Compile-time constants | `constexpr` PascalCase | `constexpr uint32_t MaxLights = 256;` |
| Macros | `MP_` + UPPER_SNAKE | `MP_CORE_ASSERT`, `MP_PROFILE_FUNCTION` |
| Enums | `enum class`, PascalCase values, `None = 0` first when there is a "none" | `enum class LightType { Directional = 0, Point, Spot };` |
| Accessors | `GetX()`, `SetX()`, `IsX()`/`HasX()`; events `OnX()` | `IsActive()` |
| Pointers/references | attached to the type | `Entity* entity`, `const Scene& scene` |
| Ownership | `Scope<T>` (unique), `Ref<T>` (shared), raw pointer/reference = non-owning | `Scope<Window> m_Window;` |
| Braces | new line for classes, functions, control statements; same line for namespaces and lambdas | |
| Single-statement bodies | braces optional (Hazel); if one branch of an if/else has braces, all do | |
| Class layout | `public:` first; separate `private:` sections for methods and for data; one-line getters inline | |
| Includes (.cpp) | `"mppch.h"`, own header, engine headers (quoted, rooted at `src/`), then third-party/std (`<>`); groups separated by blank lines | |

```cpp
#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/glm.hpp>

namespace Melaphyre {

	struct SceneRendererSpecification
	{
		uint32_t Width = 1280;
		uint32_t Height = 720;
		bool EditorOverlays = false;
	};

	class SceneRenderer
	{
	public:
		explicit SceneRenderer(const SceneRendererSpecification& specification);
		~SceneRenderer();

		void SetViewportSize(uint32_t width, uint32_t height);
		void Render(const Ref<Scene>& scene, const glm::mat4& viewProjection);

		uint32_t GetWidth() const { return m_Specification.Width; }
	private:
		void CreateRenderTargets();
		void ShadowPass();
	private:
		SceneRendererSpecification m_Specification;
		Scope<RenderTargets> m_Targets;
		bool m_NeedsResize = false;
	};

}
```

```cpp
#include "mppch.h"
#include "SceneRenderer.h"

#include "Melaphyre/Renderer/GraphicsDevice.h"

namespace Melaphyre {

	SceneRenderer::SceneRenderer(const SceneRendererSpecification& specification)
		: m_Specification(specification)
	{
		MP_PROFILE_FUNCTION();

		CreateRenderTargets();
	}

	void SceneRenderer::SetViewportSize(uint32_t width, uint32_t height)
	{
		if (width == 0 || height == 0)
			return;

		if (m_Specification.Width != width || m_Specification.Height != height)
		{
			m_Specification.Width = width;
			m_Specification.Height = height;
			m_NeedsResize = true;
		}
	}

}
```

Lambdas keep their opening brace on the same line, `[&](Entity entity) {`, which is the one
deliberate deviation from Hazel because clang-format can express it reliably. Shaders (HLSL),
Lua and C# follow the same naming spirit: HLSL and C# use PascalCase types/functions; Lua
uses PascalCase for engine namespaces/functions and camelCase for locals and properties.

## Engineering rules

- **Errors**: invalid *input* (files, scripts, RPC parameters, user data) is never an
  assertion. Return `bool`/`std::optional`/`Result<T>`, log with context (file, entity,
  field), keep running. Assertions are for programmer errors and invariants only.
- **Exceptions** stay inside third-party boundaries (yaml-cpp, sol2, std::filesystem,
  nlohmann::json): catch them where they arise and convert them to errors. No exception may
  cross a module API or reach the main loop. No silent `catch (...)`.
- **Logging**: `MP_CORE_*` in the engine, `MP_*` in applications; never `printf`/`std::cout`
  (except the CLI's own output). Messages name the thing that failed.
- **Memory**: RAII everywhere; no naked `new`/`delete`. GPU resources are NVRHI handles with a
  debug name. Destroying an entity must never leave dangling references (systems listen to
  `OnEntityDestroyed`).
- **Threads**: scene, scripting, editor and rendering submission on the main thread. Jolt and
  miniaudio own their threads; data crosses threads only through explicit queues or
  `Application::SubmitToMainThread`.
- **Platform**: OS headers only under `src/Platform/`. Paths are `std::filesystem::path`,
  strings are UTF-8. Include paths are **case-exact** (Linux/macOS are case-sensitive).
  No compiler-specific extensions outside `Base.h` macros.
- **Reflection first**: per-component behaviour (serialization, inspector, RPC, Lua, C#)
  comes from the reflection registry. Hand-written code is for genuinely special cases.
- **Data formats**: YAML with PascalCase keys and a `FileVersion`; loaders accept old versions
  or fail with a clear message; writers are atomic (temp file + rename).
- **Performance**: no per-frame heap churn in hot paths; `MP_PROFILE_FUNCTION()` on
  significant functions (the profiler is in every build, off until switched on; `profiling` skill); GPU
  work batched per pass, each pass in a `RenderPassScope` (marker, CPU scope, GPU timing).

## Testing rules

- Framework: doctest (`Melaphyre-Tests/`), one folder per module, registered with CTest.
- Tests are deterministic: fixed timesteps, seeded randomness, no sleeps, no order dependence.
- GPU tests use the headless device with validation layers and **fail on any validation
  message**; without a Vulkan device they are reported as skipped.
- Scripting: every bound Lua function/property has a test in `Melaphyre-Tests/Lua/`; the
  coverage test enforces it.
- Components: every user-facing component appears in `Projects/FeatureTest`; a test enforces it.
- The FeatureTest's in-game Lua suites use every Lua API member (`--api-coverage`): a new binding
  needs a FeatureTest check too (the `runtime-and-export` skill).
- Sample games built with the editor's tools (`Projects/Prismfall`) keep an in-game self-test scene;
  `Scripts/test.py` ("Sample games") and CTest run it, so an engine change that breaks a real game fails.
  Never change a sample game's content to make it pass: fix the engine.
- Editor: commands are tested through the `CommandRegistry`, including undo/redo.
- Editor bugs reported from the window are first repeated in the window, from the person's steps, with
  `Scripts/drive_window.py` (real mouse and keyboard input, Windows; the `editor-ui` skill): the headless
  UI harness only starts from states a test thought of.
- Run `python Scripts/test.py` before every commit and paste the summary in the commit body.

## Git workflow

- `main` always builds and passes every test. Work happens on `feature/<topic>` branches.
- Parallel work uses worktrees: `git worktree add .worktrees/<topic> -b feature/<topic>`.
  Each worktree has its own `build/`. Remove finished worktrees with `git worktree remove`.
- Commit message: `Module: Imperative summary` (≤ 72 chars), a blank line, then what and why,
  then the test summary. End with the `Co-Authored-By` trailer your tooling requires.
- Feature branches stay local until reviewed. Merge reviewed branches into `main`
  (`git merge --no-ff`), re-run the full tests on `main`, then push `main` to both remotes:
  `git push origin main` and `git push local main`.
- Remotes: `origin` is the public GitHub repository `git@github.com:TormentedEmu/Melaphyre.git`
  (SSH through the Windows OpenSSH agent, `core.sshCommand`; the GitHub CLI is logged in for
  `gh`), `local` is the bare backup repository `Remote/Melaphyre.git` inside this folder (ignored).
  Both use SHA-1 object IDs. Only push what the user asked to publish (everything pushed to `origin`
  is public): `main` after local tests.

## Review checklist (before every commit)

1. **Correctness**: edge cases (empty scene, invalid entity, missing asset, zero/negative scale,
   NaN, zero-size viewport), lifetimes (EnTT views while creating/destroying, handles after
   destruction), error paths, threading.
2. **Robustness**: malformed files, script errors and bad RPC input are reported, never fatal.
3. **Tests**: new behaviour covered; regression tests for fixes; GPU tests validation-clean;
   `Scripts/test.py` green.
4. **Style**: Hazel conventions above; `Scripts/format.py --check` clean.
5. **Architecture**: module boundaries, reflection over hand-written code, no OS code outside
   `Platform/`, no new global state without a reason.
6. **Portability**: would compile on GCC/Clang and macOS — case-exact includes, no MSVC-isms,
   no Windows types in shared headers.
7. **Docs and skills**: `Docs/*` and `.claude/skills/*` updated when behaviour or workflow changed.

## Skills

Task recipes live in `.claude/skills/<name>/SKILL.md`. Use them; update them when the recipe
changes.

| Skill | Use it to |
|-------|-----------|
| `build-and-test` | configure, build, run tests, read failures |
| `code-review` | run the pre-commit review over a diff |
| `add-component` | add a component end to end (struct → reflection → inspector → scripting → tests) |
| `assets` | load assets, .meta files and handles, text references, hot reload, add an importer |
| `lua-api` | extend or change the Lua scripting API with docs, annotations and coverage tests |
| `write-lua-scripts` | write game behaviours in Lua: properties, lifecycle, coroutines, common patterns |
| `lua-debugging` | debug game scripts with the `debug.*` commands (breakpoints, conditions, logpoints, run to a stop, stack, variables, evaluate, stepping, errors), attach VS Code; change the Lua debugger |
| `renderer` | add a render pass or shader; render tests |
| `audio` | audio engine, clips, AudioSource playback and spatialization, the mixer's buses and effects (`AudioMixer`); deterministic audio tests |
| `navigation` | NavMeshSurface baking (Recast), the .navmesh asset and its validation, NavMeshAgents (Detour crowd), NavMesh queries, `navigation.*` commands; navigation tests |
| `physics` | change the Jolt physics module, joints (hinges, sliders, ropes, breaking); deterministic physics tests |
| `editor-control` | drive the editor over CLI / JSON-RPC / MCP / headless batch |
| `editor-ui` | change the windowed editor UI: panels, inspector widgets, shortcuts, the UI harness; reproduce reported UI bugs in the real window |
| `make-a-game` | build a complete game through the editor tools (scenes, scripts, play-testing, export) |
| `game-ui` | game UI and 2D sprites: canvases, anchors, buttons, sliders, navigation, HUDs, menus, sprite sheets |
| `csharp-plugins` | write, build and debug C# plugins; change the .NET host and its interop |
| `runtime-and-export` | run games with `Melaphyre-Runtime` (test runs, exit codes), export and verify them, maintain the FeatureTest |
| `animation` | skinned characters: glTF skins and clips, animator controllers, root motion, attachments, GPU skinning, `animation.*` commands, tweens |
| `networking` | multiplayer: transport, protocol, sessions, replication, `Network` APIs, `network.*` commands, `--server`/`--connect`; network tests |
| `particles` | particle effects: the ParticleSystem component, bursts, shapes, curves and gradients, texture sheets, the edit-mode preview, `particles.*` commands, deterministic effect tests |
| `materials` | shading models (Lit, Unlit), HLSL surface shaders and their parameters, compile errors, hot reload, `material.*`/`asset.*` authoring, Lua and C# access, the surface shader pipeline |
| `input` | named input actions (maps, composites, dead zones, modifiers), the player's overrides and interactive rebinding, `Input.GetAxis`, `InputActions` in Lua and C#, `inputActions.*` commands; tests with injected input |
| `profiling` | find why a game is slow: `profiler.*` captures and summaries (slowest scopes, GPU passes, scripts, CPU-vs-GPU verdict), `--profile` runs, `Profiler.BeginSample` markers; change the profiler and its panel |

## Known gotchas

(Append concrete lessons here as they are learned: symptom → cause → fix.)

- **clang-format mangles lambdas passed as call arguments** (deep, misaligned indentation):
  define them as named functions (anonymous namespace) or named local variables first.
- **Macro bodies** keep their hand-written layout: wrap them in `// clang-format off/on`.
- **`Entity` is incomplete in `Scene.h` / `SceneSystem.h`**: no default arguments of type
  `Entity` and no inline bodies taking `Entity` there; use overloads and out-of-line definitions.
- **Random IDs in tests**: anything derived from a random `UUID` (for example whether it exceeds
  `INT64_MAX`) must not change what a test asserts; compare IDs, not their representation.
- **doctest "Expression Too Complex"**: `CHECK(a || b)` does not compile; compute a `bool` first.
- **`std::filesystem::path::is_absolute()` is false for `/abs` on Windows**: validate relative
  paths with `has_root_path()` and reject a leading `..`.
- **Shell heredocs eat backslashes**: a Python patch script fed through a Bash heredoc turned
  `'\0'` into a real NUL byte in a C++ file. Edit C++ with the Edit tool, or write patch scripts
  to a file and use raw strings; after scripted edits check for NUL bytes.
- **`glm::eulerAngles` is wrong near yaw ±90°**: use `Math::QuatToEulerDegrees` (matrix-based,
  one shared singularity decision).
- **Untrusted readers need limits**: YAML aliases can build self-referencing nodes and exponential
  expansions; every recursive reader carries a depth limit and an element budget.
- **Windows process launching**: `SearchPathW(nullptr, ...)` searches the current directory before
  PATH, and `CreateProcessW` runs `.bat`/`.cmd` through `cmd.exe` (arguments re-parsed). Use
  `Process::FindExecutable` (PATH only); batch files are refused.
- **miniaudio sound groups delay stops**: a voice stopped inside an `ma_sound_group` kept sounding
  for up to 480 frames (the group caches its inputs and resamples once more). Route voices through
  a passthrough node (`AudioBus`) instead; passthrough nodes read inputs straight to the output.
- **miniaudio custom nodes need `onProcess`**: `ma_node_init` returns `MA_INVALID_ARGS` for a vtable
  without a processing callback, even for passthrough nodes; give them an empty one.
- **`ma_engine_read_pcm_frames` reads 0 frames when nothing is attached** (and fills silence): treat
  a short read as silence, not as a failure.
- **Audio tests must own the audio engine**: the test process starts an Offline engine with job
  threads; tests that render use `ScopedAudioEngine` (manual jobs, no ramps) and restore it.
- **A vendored `assert()` hangs automated runs on Windows**: MSVC Debug CRTs show a modal
  "Assertion failed" dialog (ImGui's `IM_ASSERT`, NVRHI). `Platform::DisableErrorDialogs()` (called
  by `ApplicationMain` and the test main) sends the report to stderr and ends the process; new
  entry points must call it too.
- **NVRHI clears do not keep their texture alive**: `clearTextureFloat`/`clearDepthStencilTexture`
  record no reference, so a texture released right after a clear may be destroyed while the GPU
  still uses it. Draws (framebuffers), binding sets, copies, `writeTexture` and `setTextureState`
  do hold references; keep the handle or call `setTextureState` first. (A `SceneRenderer` frame without a
  camera only clears its targets: resizing the editor's Game view of such a scene destroyed images in use
  until `ClearTargets` set their states.)
- **A closed NVRHI command list must be executed**: one that was opened and closed but never
  executed keeps its command buffer in a reference cycle; `vkDestroyDevice` then reports a leaked
  `VkCommandBuffer` and `VkCommandPool` (`VUID-vkDestroyDevice-device-05137`).
- **NVRHI's `writeBuffer` rounds small writes up to whole 32-bit words** (`vkCmdUpdateBuffer` for
  up to 64 KiB): it reads up to 3 bytes past the source and overwrites up to 3 bytes after the
  range. Pad the source (ImGui's index buffer does) or use `GraphicsDevice::UploadBuffer`, which
  copies unaligned sizes from a staging buffer.
- **Array and cube textures need array views**: NVRHI's validation rejects a `Texture2D` SRV
  dimension on `Texture2DArray`/`TextureCube` resources; view one slice as a one-slice
  `Texture2DArray` and declare `Texture2DArray` in HLSL (see `MP_MIP_ARRAY` in `Mip/Downsample.hlsl`).
- **No `;` in test-case names**: CMake's test discovery splits names at semicolons, and the CTest
  entry then runs no test case (reported as skipped thanks to the `SKIP_REGULAR_EXPRESSION`; it used
  to pass silently). Commas are fine (escaped).
- **ImGui icon fonts need a reference size**: `ImFontConfig::GlyphMinAdvanceX` asserts unless the
  font is added with a non-zero size (the base font size), even with dynamic fonts.
- **One Vulkan device per process**: vulkan.hpp's dispatcher is global (device-level pointers of the
  last device). Tests share `GpuTestEnvironment`'s device; a test that needs its own calls
  `GpuTestEnvironment::SuspendDevice()` first.
- **Nested ternaries get re-wrapped by clang-format** (`a ? x : b ? y : z` splits mid-expression):
  use a small helper function or if/else.
- **Jolt SIMD types as struct members** (`JPH::Vec3`, `Quat`, `MassProperties`, `ShapeCastResult`)
  trigger MSVC C4324 (alignment padding) → `/WX` error: store glm values or scalar fields and
  convert at the call (`Physics/Jolt/JoltUtils.h`). Locals are fine.
- **Deriving from Jolt classes links only with RTTI on Linux and macOS**: a subclass of a Jolt class
  whose first virtual function is defined in Jolt (`JPH::GroupFilter`) needs Jolt's typeinfo; Jolt is
  therefore built with `CPP_RTTI_ENABLED` (`Melaphyre/vendor/CMakeLists.txt`). MSVC links without it, so
  a Windows build alone does not catch the "undefined reference to typeinfo" error.
- **Jolt asserts on huge finite vectors**: it squares lengths (velocity clamping), so a velocity
  of 1e30 overflows to infinity and asserts. Physics APIs reject vectors longer than 1e12.
- **Jolt asserts on kinematic mass**: `MotionProperties::GetInverseMass()` asserts the body is
  dynamic; use `GetInverseMassUnchecked()` for kinematic bodies. Physics tests fail on any Jolt
  assert (`PhysicsSystem::GetAssertFailureCount`) and print its message.
- **Physics changes apply at the next fixed step**: a collider added (or a transform edited) this
  frame is invisible to queries until then, like Unity with `autoSyncTransforms` off. Tests step
  once before querying.
- **Interpolated bodies lag one step**: after a frame of exactly one fixed step the alpha is 0, so
  an `Interpolate` rigidbody's transform shows the previous step. Read the simulated pose with
  `PhysicsScene::GetBodyInfo` or set `Interpolate = false` in tests. In `OnFixedUpdate` transforms show the
  simulated pose (`ISceneSystem::OnBeforeFixedUpdate`): while they showed the interpolated one there,
  `MovePosition(transform.position + velocity * dt)` went at half its speed.
- **Jolt takes a character that sinks more slowly than its ground for one leaving it** (`CharacterVirtual`
  compares their velocities): on a descending lift it reported "in the air" every frame until the ground's
  downward motion was part of the character's own move (`JoltScene::RideGround`).
- **Restitution and friction combine as the average** (Unity's default), so a restitution-0 ball
  still bounces on a restitution-1 floor.
- **cgltf 1.15 sparse accessors**: `cgltf_accessor_unpack_floats` reads sparse values with the base
  view's byte stride (garbage for interleaved bases) and leaves snorm `-128/127` unclamped; use
  `GltfAccessors::UnpackFloats/UnpackIndices`, never the cgltf unpackers directly.
- **cgltf names are raw JSON tokens**: `é` stays escaped; pass every name and image URI through
  `GltfDocument::DecodeName` (`cgltf_decode_string`), URIs also through `cgltf_decode_uri`.
- **MikkTSpace and glTF UVs**: feed `(u, 1 - v)`; with raw glTF UVs every tangent sign flips.
  MikkTSpace works per face corner: re-weld by (vertex, tangent), never average into shared vertices.
- **`LinearToSrgb(1.0f)` is not 1** in float with the textbook formula (1.0000001): `ColorSpace`
  special-cases the end points so imported white stays exactly white.
- **`.meta` files written by the editor come back through the watcher**: compare the file's text hash
  with the one last written/read (`m_KnownMetaHashes`) before treating it as a user edit, or every
  write re-imports the asset.
- **Watcher moves**: report removals after two polls like additions, or a move's removal and
  addition land in different batches and the handle is lost.
- **Case-insensitive file systems** (Windows, macOS) open `Wood.png.meta` for `wood.png` and report
  both spellings as existing: a case-only rename looked like a copy (new handles) and a scan deleted
  an in-use `.meta` as an orphan. Compare files with `std::filesystem::equivalent`, check orphans with
  `Exists`, and register paths in their on-disk case.
- **stb_truetype trusts its input** (heap overflows, endless loops and asserts on hostile fonts):
  `FontValidator` mirrors every read of stb_truetype 1.28; re-check it when upgrading stb.
- **A partial directory listing looks like mass deletion**: listings that hit an error return
  `std::nullopt` and the scan or poll is skipped, never treated as "files gone".
- **sol2: `sol::stack::push(L, lambda)` pushes callable userdata, not a function**: use
  `sol::as_function(...)` (the `LuaApiBinder` does). **MSVC gives every instantiation of one lambda
  the same demangled name**, and sol2 keys metatables by that name, so different lambdas share (and
  mix up) metatables: bind named function objects (`LuaBinding::Wrapped<...>`), not lambdas from a
  template.
- **sol2 tells instance properties from static ones by the first parameter's type**: put `self`
  first and `sol::this_state` last in property getters/setters, or sol2 reads `self` from the wrong
  stack slot ("stack index 3, expected userdata, received no value").
- **sol2's trampoline did not convert C++ exceptions of bound function pointers** (MSVC): the
  exception escaped to Lua's `catch (...)`, so `pcall` returned `false` plus a stray stack value.
  `LuaApiBinder` wraps every callable to turn `std::exception`s into Lua errors itself.
- **Lua bindings may run on a coroutine thread**: use the `lua_State*` the binding received for
  everything that touches the caller's stack (`LuaContext::LoadChunk(L, ...)`,
  `ProtectedInvokeOn(L, ...)`). Using the main state from inside a coroutine pushed values onto the
  wrong stack (`require` called a table, `SendMessage` hit an API-check abort).
- **Lua C-call recursion needs a big native stack**: `SendMessage` recursing 98 levels (Lua's
  `LUAI_MAXCCALLS` limit) overflowed Windows' default 1 MiB main stack in Debug. Executables link with
  an 8 MiB stack (`mp_configure_executable`); keep deep recursion tests.
- **NVRHI's validation counts push constants as a constant-buffer register** (D3D12 root constants): a
  binding layout with `ConstantBuffer(0)` and `PushConstants(0, ...)` fails with "duplicate bindings".
  Put push constants in slot 1 there (`PushConstantSlotWithCB`); Vulkan ignores the slot. The pushed
  size must equal the layout's size exactly.
- **dxc's `#pragma once` does not merge one header reached through two include paths** (relative to the
  including file and through `-I`): headers shared by C++ and HLSL (`shaders/Include/ShaderInterop`)
  use include guards.
- **Read-only depth attachments trip synchronization validation**: NVRHI always stores attachments, which
  counts as a write the read-only layout's barrier does not cover (`SYNC-HAZARD-WRITE-AFTER-WRITE`). Bind
  depth writable and use pipelines without depth writes for test-only passes.
- **dxc compiles `discard` to `OpDemoteToHelperInvocation` for Vulkan 1.3**: the device enables
  `shaderDemoteToHelperInvocation` (required by Vulkan 1.3); without it every alpha-tested shader is a
  validation error.
- **Vertex input layouts must feed exactly what the vertex shader reads**: extra attributes raise
  `WARNING-Shader-OutputNotConsumed`. Use the `VertexLayout` matching the shader (`RendererContext`).
- **An asset's version changes on its first load**: read `GetAssetVersion` after `GetAsset`, or the next
  lookup in the same frame sees a "new" version and rebuilds. Caches never free entries mid-frame
  (callers hold pointers until the frame ends): rebuilt entries are retired until the next frame.
- **`nvrhi::utils::ScopedMarker` must end before `close()`**: a marker scoped to the lambda that also
  closes the list records `endMarker` on a closed list. Use `beginMarker`/`endMarker` around the frame.
- **`UUID()` generates a random id**: `std::array<AssetHandle, N> handles = {}` holds random handles; write
  the zeros (`{ 0, 0, ... }`).
- **`std::clamp(v, lo, hi)` asserts when lo > hi** (MSVC debug): with optional bounds, clamp to each
  bound separately.
- **Euler angles have a singularity at ±90° about Y** (`Quat.Euler(0, 90, 0).eulerAngles` is
  `(-180, 90, 180)`, the same rotation): compare rotations (`Quat.Angle`), not Euler triples.
- **A Lua namespace named like a component** (`Camera`) collides with the component's Lua type in the
  API registry and the annotations unless it is registered before `RegisterComponentBindings`; the
  component is then documented as `<Name>Component` (like `Transform`).
- **`AssetManagerBase::ResolveReference(text, type)` fails for an asset of another type** instead of
  returning it: resolve again without a type to report "expects a Texture2D (got a StaticMesh)"
  rather than "not found" (`ResolveAssetArgument` does).
- **Removing a memory asset sends `AssetEvent::Removed`** and its type is gone by then: listeners must
  recognise their own assets (`AssetScriptProvider` rebuilt the script definitions for every material
  a Play session removed when it treated each removal as a script change).
- **doctest's `--test-case` filter splits at commas**: select test names that contain commas with
  wildcards (`--test-case="*Scene.Load finds*"`).
- **Collectible plugin contexts are pinned by framework caches**: System.Text.Json keeps reflection
  accessors of every type it serialized (also with default options), so an unloaded plugin stayed in
  memory. `PluginLoader` calls the framework's `MetadataUpdateHandler` `ClearCache` methods before
  waiting, and each plugin owns its `JsonSerializerOptions`.
- **An exception keeps its plugin alive while it is reachable**: its stack trace references the
  plugin's methods. Waiting for a failed load's context inside the `catch` never succeeded; capture the
  message in a `NoInlining` method and wait after it returned.
- **`libnethost.lib` before .NET 11 cannot link into /MD builds** (C++ with
  `/FAILIFMISMATCH:RuntimeLibrary=MT_StaticRelease`); 11+ is C but names `LIBCMT` and exports
  `get_hostfxr_path` (every executable got a `.lib`/`.exp`). `cmake/MelaphyreDotNet.cmake` links 11+
  statically with `/NODEFAULTLIB:LIBCMT /NOIMPLIB /NOEXP` and older packs through `nethost.dll`.
- **`dotnet build` under Ninja**: build servers outlive the build and keep the output pipe open; pass
  `--disable-build-servers`. `--artifacts-path` keeps `obj/` out of the source tree.
- **Lua C functions start with only `LUA_MINSTACK` (20) stack slots**: converting deeply nested tables
  with `LuaValue::ToValue`/`Push` overflowed it (an api_check abort in Debug, memory corruption in
  Release). Call `luaL_checkstack` before converting arbitrary values (`Plugins.Call` reserves 256).
- **A range-for over a member of a temporary dangles (C++20)**: `for (auto& [k, v] :
  MakeJson().items())` destroys the JSON before the loop runs; it crashed every Lua error path of
  `lua.exec`. Bind the temporary to a named local first.
- **A crashed doctest case hides every later case**: after a SIGSEGV doctest stops (and the process
  may hang on exit with worker threads alive), so "24 passed" can mean "the rest never ran". Run the
  case alone with `--test-case="..." -s` and look at the last passing assertion.
- **Line protocols on pipes**: `fread` blocks until its buffer is full, so read stdin (MCP) with
  `fgets`/`std::getline`; every message written must end with a newline (a missing one left
  clients waiting forever).
- **`cmake --build` from Git Bash fails with "Cannot open include file: 'filesystem'"**: the VS
  developer environment is missing; use `python Scripts/build.py` (it imports it).
- **Parallel agents share the session scratchpad**: keep temporary files in a subfolder named after
  your worktree, never at the scratchpad root.
- **Exit codes set while layers detach were lost**: `ApplicationMain` read `GetExitCode()` before the
  application destroyed its layers, so faults in `OnDestroy` (the runtime stops its scene in
  `OnDetach`) could not fail a run. It calls `Application::DetachAllLayers()` first.
- **`Sleep()` on Windows waits a whole system tick (15.6 ms)**: a frame limiter built on it cannot hold
  60 fps. `Platform::SleepUntil` uses a high-resolution waitable timer and spins the last 0.5 ms.
- **Script entries in hand-written scenes need `!asset`**: `Script:` values inside `ScriptComponent`
  entries are schema-less, so a plain path stays a string ("is not an ID"); write
  `Script: !asset Assets/Scripts/Player.lua` (or the handle).
- **Coroutines resume inside `OnUpdate`**, after the behaviours' `OnUpdate` calls and before
  `OnLateUpdate`: a test that waits one frame sees that frame's `OnUpdate`, not its `OnLateUpdate`.
- **Runtime test runs count engine errors, not script messages**: anything logged at error level by the
  `Core` logger (script faults, failed imports, Vulkan validation) is a failure; `Debug.LogError` and C#
  `Log.Error` are not. FeatureTest checks of error paths must use raised Lua errors (`toFail`), never
  faults or broken assets that the engine logs.
- **Structural changes reach systems through notifications, not polling**: physics re-resolves only
  entities the scene reported (`OnEntityActiveChanged`, `OnEntityParentChanged`, EnTT construct/destroy
  signals). Change the active flag with `Entity::SetActive` (or `SetComponentField`) while a scene runs;
  a direct write of `EntityInfoComponent::Active` is found only by the next `UpdateWorldTransforms()`, and
  `RelationshipComponent` must only change through `Scene::SetParent`.
- **stb_truetype sized bitmaps from untrusted glyph boxes**: `stbtt_GetGlyphSDF` mallocs `width * height`
  from the glyph header, so an inverted box asked for ~2^64 bytes (AddressSanitizer:
  allocation-size-too-big; a plain build got NULL and carried on). `FontValidator::ValidateGlyph` rejects
  inverted boxes; check sizes stb derives from input before it allocates.
- **Component methods receive omitted trailing arguments as `None`**: Lua and C# pad the argument list to
  the method's parameter count, so `arguments.size() > 1` is always true for a two-parameter method.
  `rb:AddForce(v)`, `controller:Move(v)` and `source:PlayOneShot(clip)` failed until the methods checked
  the value's type; test an optional parameter with `index < size && type != ValueType::None`.
- **`--cmake-arg -DNAME=VALUE` is rejected by argparse** ("expected one argument": the value looks
  like an option): write `--cmake-arg=-DNAME=VALUE`.
- **`fmt::join` needs `<spdlog/fmt/ranges.h>`**: Windows builds got it by accident through spdlog's
  wide-character support (`fmt/xchar.h`); GCC and Clang did not. `Core/Log.h` includes it.
- **GNU ld resolves static libraries in order**: a library must come after the ones that use it, and
  CMake only knows the order from `target_link_libraries`. Upstream NVRHI never says that `nvrhi_vk`
  uses `nvrhi` (MSVC's linker does not care); `vendor/CMakeLists.txt` adds the dependency.
- **`glfw3.h` includes `<GL/gl.h>` unless `GLFW_INCLUDE_NONE` is defined**: Windows always has that
  header, Linux only with the Mesa development package. Every target that includes GLFW defines it
  (the engine's two files do, and the `imgui` target for its GLFW backend).
- **Distribution-built .NET SDKs name the host pack after the distribution**
  (`Microsoft.NETCore.App.Host.ubuntu.26.04-x64`, not `linux-x64`): `MelaphyreDotNet.cmake` tries the
  portable name, then any pack for the architecture.
- **GCC and Clang's `-Wextra` warn about partly initialized aggregates**
  (`-Wmissing-field-initializers`, also for designated initializers): the engine relies on default
  member initializers, so `MelaphyreWarnings.cmake` turns that one warning off.
- **Test case names must not contain `[` or `]`**: the post-link test discovery (`doctest_discover_tests`)
  reads the test list as a CMake list, where an unbalanced bracket joins every later name into one
  argument; the link step then failed with "Result: name too long" (and before that, dozens of tests
  had merged into one bogus CTest entry). A `;` splits a name into two CTest entries that match nothing;
  `test.py` and CI run doctest directly, so they are unaffected.
- **GCC rejects a member named like a type the class uses** (`-Wchanges-meaning`, an error since GCC 13):
  `struct World { Ref<Scene> Scene; };` changes what `Scene` means inside the class; MSVC compiles it.
  Name such members after their role (`Ref<Scene> Level`).
- **Mesa prints `TU: error: ... failed to open device /dev/dri/renderD128` in WSL**: its Turnip driver
  probing a device it cannot use; harmless noise on stderr, not an engine error.
- **Machines without a GPU log loader errors** ("Found no drivers!"): they counted as engine errors and
  failed headless test runs that correctly started without graphics. Messages of the Vulkan loader
  (`pMessageIdName` "Loader Message") are logged as warnings and never counted as validation messages.
- **Other programs' Vulkan layers break the loader, not the engine**: an uninstalled overlay (Epic Online
  Services) left its implicit-layer registry entry behind, and the loader's "Failed to open JSON file"
  error failed every GPU test, smoke run and export verification on that machine. Loader messages are
  tallied apart (`ValidationMessageStats::LoaderMessages`, noted after the "Graphics validation" line);
  fix the machine (remove the stale entry under `HKLM\SOFTWARE\Khronos\Vulkan\ImplicitLayers`, or
  repair the program) only when its layer actually loads and misbehaves.
- **ImGui shortcuts called from a child window miss the focus route**: `ImGui::Shortcut(..., RouteFocused)`
  inside `BeginChild` never fired while the panel's root window had focus (the Hierarchy's W/E/R). Call
  `ShortcutRegistry::ProcessScope` from the panel's own window, after `EndChild`.
- **ImGui combo strings with `\0` before a digit are octal escapes**: `"1k\02k\04k\08k\0"` silently
  turns `\02` and `\04` into other characters and `\08` is C4125 under `/WX`. Write adjacent literals,
  `"1k\0" "2k\0"`.
- **Layout maths on the first frames sees zero-size regions**: `std::clamp(x, min, available * 0.5f)`
  asserted (lo > hi) while a docked panel was still 0 px wide. Clamp with `std::min(std::max(...))` when a
  bound comes from the current layout.
- **ImGuizmo only activates when no ImGui item is hovered**: draw viewports with `ImGui::Image` (no item
  ID), not `InvisibleButton`/`ImageButton`, and give it `EditorCamera::GetGizmoProjection()`, never the
  reversed-Z projection (objects behind the camera were drawn mirrored).
- **ImGui reports ID conflicts only for the hovered item**: a harness test that never moves the mouse
  checks nothing. Sweep the mouse over the panels (`EditorUiHarness::SweepMouse`).
- **ImGui applies a text field's typed buffer to whichever item has its ID in the next frame**: a name
  typed for one entity renamed the next one selected. Put widgets that show a changing target under
  `PushID` of the target.
- **Replacing the data an `ImGuiListClipper` loop indexes, inside the loop, reads past its end**
  (opening a folder from the Project browser's list): record the request and apply it after the loop.
- **Focusing a window (`SetNextWindowFocus`, `SetWindowFocus`) closes open modal popups**: a remote
  `editor.openWindow` made the unsaved-changes prompt vanish. Keep focus requests pending while
  `ImGui::GetTopMostPopupModal()` is set.
- **`ImGuiConfigFlags_NoMouse` does not stop mouse buttons**: a click still unfocused every window at
  the end of the frame (ending the game's input ownership). Claim the mouse keys with
  `ImGui::SetKeyOwner(..., ImGuiInputFlags_LockThisFrame)` before the windows draw.
- **Harness clicks are timed**: two presses at the same point within 0.30 s (18 frames at 60 Hz) are a
  double-click (a drag field turns into text input), and a new auto-sized window moves after its first
  frame; wait between presses and read rectangles a frame after a window appears.
- **An exit code of 0 proves nothing**: `build.export` once "verified" a stale Dist runtime that predated
  the game player (300 empty frames, no game loaded, `passed: true`). Exports now refuse a runtime whose
  build identity (`--version`) is not the editor's, and verification needs the game's own report
  (`--verify-report`: start scene loaded, every frame run). Never accept a child process's exit code as
  the only evidence that it did its job.
- **The editor's game frames are not application frames**: `play.step`/`play.wait` run hundreds of play
  frames inside one application frame, so anything advanced per application frame falls behind game time
  (the offline audio pump did: one-shots never ended and 256 of them hit the voice limit). Advance such
  state per play frame (`EditorContext::RunPlayFrame`; audio through `AudioGameClock`).
- **Engine lookups behind script APIs run per call, per script, per frame**: `Scene::GetPrimaryCameraEntity`
  walked (and copied) the whole hierarchy for every `Camera.WorldToScreenPoint`/`Camera.main`, which made a
  230-entity HUD game spend two thirds of its frame there. Answer such questions from a view over the
  few entities that matter (components), not from `GetEntitiesInHierarchyOrder()`.
- **Windows text-mode stdout writes `\r\n`**: a child's `"...\n"` arrives as `"...\r\n"`; trim line ends
  before comparing process output.
- **A truncated scene file is still valid YAML**: a file cut at a line end parsed into fewer entities and
  loaded as a smaller scene. Scene and prefab files end with `EntityCount` (FileVersion 2), checked on
  load; a format that must detect truncation needs something written last.
- **ImGui windows without a saved place all open at (60, 60)** and auto-fit to their content, so panels
  whose content stretches to the window (child regions, lists) open tiny. Floating panels declare
  `GetDefaultFloatingSize`/`GetMinimumFloatingSize` (cascaded first-use place, minimum size).
- **ImGui table cells clip to their column**: a widget that must span the label and value columns (a
  vector's numbers on their own line) goes through `Widgets::BeginFullRow` (the table's background
  channel, clipped to the whole table).
- **Apple's libc++ has no floating-point `std::from_chars` before macOS 26** (the engine targets
  13.0): parse floating-point text with the vendored `fast_float::from_chars` (same rules, every
  platform); `std::from_chars` stays for integers.
- **Never let doctest print a `std::filesystem::file_time_type`**: `CHECK(a == b)` on file times
  stringifies both sides, and libc++ formats them with floating-point `std::to_chars`, unavailable
  before macOS 13.3, so the macOS build fails. Compare into a `bool` first, then `CHECK` the bool.
- **Timing tests check lower bounds only, counted from the first limited frame**: `FrameLimiter`'s
  first frame only starts its clock, so frame N after setting `Application.targetFrameRate` comes
  at least N−2 periods later. A bound that needs a slow first frame passed with graphics and failed
  on CI runners without a Vulkan driver (headless frames take a millisecond).
- **No Vulkan driver often means no validation layer either** (GitHub's Windows runners): the layer
  is checked first, so the GPU test environment retries without validation before calling a
  missing layer a broken setup (`ClassifyDeviceFailure`).
- **One definition per name, across libraries**: the editor had its own `Melaphyre::Base64` whose
  `Decode` returned a `std::string`, next to the engine's returning bytes. MSVC puts return types
  into symbol names and libstdc++ tags `std::string` returns (`[abi:cxx11]`), so Windows and Linux
  linked both; libc++ (macOS) gave both one symbol, the linker kept the editor's, and the engine's
  callers read a string as a vector (the macOS unit tests hung). Reuse the engine's utilities
  instead of adding a same-named class in the editor; `Scripts/check_symbols.py` (Linux CI; run it
  on a Linux build) fails on any name defined twice.
- **Preset primitives come with colliders**: a sword built from Cube/Cylinder/Sphere entities and
  attached to a hand bone overlapped its owner's CharacterController, which slid away at 7 m/s and
  fell through the ground. Remove the colliders of attached props (or make them triggers).
- **Edit-mode world matrices are rebuilt before every render**: the viewport calls
  `UpdateWorldTransforms` in `PrepareScene` and then `ApplyAnimationPreview`, which poses every Animator
  (its default state, or the preview); code that needs the posed bones in edit mode must run after that, never
  cache matrices from before it. `Scene::GetWorldTransform` knows nothing of poses: editor code about what
  people see (gizmos, framing) asks `EditorContext::GetShownWorldTransform`.
- **Import settings that follow the project are resolved before the cache key** (`AssetImporter::ApplyDefaults`):
  an importer that looked at the project itself would make artifacts whose key does not name what they hold.
- **Rows numbered from 0 in several lists under one ImGui ID collide**: the Animator Inspector's
  parameter, state and transition rows all pushed `PushID(i)` under one parent, and the UI harness
  reported ID conflicts. Give each list its own `PushID("Section")` scope.
- **LNK1235 (corrupt library) after an interrupted build**: delete the named `.lib` and build again
  (from PowerShell: Git Bash's `rm -f` on a file the linker just held can fail without a message);
  a one-off LNK1201 writing a `.pdb` (mspdbsrv contention) also passes on the next build.
- **Network tests bind 127.0.0.1 and never sleep**: `0.0.0.0` raises a Windows Firewall prompt (and a
  client of a `127.x` server binds 127.0.0.1 by itself). Step frames in bounded loops (`RunUntil`,
  `StepUntil`) with `NetworkSystem::SetPollWait(1)`, so each poll may wait 1 ms for a datagram. Two game
  players in one test need a port both know (`ReserveLoopbackPort()`), one run first that writes the
  project's `.meta` files, and `--frame-rate 60` on both: test runs are uncapped, and a script's
  game-time timeout expires while the other process is still starting.
- **Scripts run inside engine calls**: `Scene::Instantiate` runs OnCreate/OnEnable and `Entity::SetActive`
  runs OnEnable/OnDisable at once, so a script can end the network session or remove a component while
  NetworkSystem code is between two lines (a crash in Spawn, a dangling map iterator in snapshots). After
  any call that may run scripts, re-check the session generation and look entities and components up again.
- **Game time is not real time for peers**: `play.wait`/`play.step` run frames back to back, so seconds of
  game time pass in milliseconds. Anything about another process (handshake deadlines, message rates)
  runs on `Platform::GetTime()`; a paused Play mode still answers its peers (`NetworkSystem::KeepAlive`).
- **Read-only reflected fields stay in component JSON, run-time-only ones do not**: `FieldFlags::RuntimeOnly`
  hides a field from serialization *and* from `component.get`, C# `GetFields` and the Inspector, so
  `NetworkIdentity.NetworkId`/`Owner` are `ReadOnly` (scene files only ever hold 0).
- **A C++ raw string ends at the first `)"`**: Lua code such as `print(x, "a")"` inside `R"(...)"` ends
  the literal early (confusing errors far away); use a delimiter, `R"lua(...)lua"`.
- **Component fields count as API members in the FeatureTest**: `--api-coverage` lists every reflected field of
  a new component (read and write) as unused until a FeatureTest suite reads and writes it, while the unit
  tests' Lua coverage test only covers bindings. Add a field test to a suite (`Suites/UI.lua`) with the
  component.
- **clang-format aligns consecutive trailing comments into one column**: a long line next to short ones pushes
  the short lines' comments far right (and a second `--fix` may still move them). Put such comments on their
  own line above the member.
- **ImGui 1.92.8 swapped `ImDrawList::AddRect`'s last two parameters**: it is `(min, max, colour, rounding,
  thickness, flags)` now, and the old order with a flags argument is a deleted overload (C2280). `AddPolyline`
  likewise takes `(points, count, colour, thickness, flags)`.
- **Literal braces in fmt format strings fail to compile as C7595** ("call to immediate function is not a
  constant expression") on MSVC: fmt checks format strings at compile time, so `"{ Time, Value }"` in an
  `Error(...)` message must be written `"{{ Time, Value }}"`.
- **`TestProject::CreateManager()` does not scan the project**: references resolve on demand, but the registry
  (`FindRecord`, sub-asset lists such as a texture's grid sprites) stays empty until the test calls
  `manager->Scan()`.
- **The UI harness display is 900 pixels high**: Inspector rows of a long component lie below it and ignore
  clicks. Scroll the panel first (move the mouse over it, `ImGui::GetIO().AddMouseWheelEvent`, a frame) and
  read the row's rectangle again (`ParticleInspectorTests.cpp`).
- **A cache must hash the bytes its producer read, not the file afterwards**: hashing an import's
  dependencies after the import lets a file rewritten during the import pair new hashes with old
  content, and the stale artifact then hits forever. Importers read through `ImportContext::ReadFile`,
  which hashes exactly the bytes it returns; results whose source hash differs from the key's are not
  stored.
- **The import cache cannot see code changes**: an artifact keyed on stale code hits forever. Bump the
  importer's `GetVersion()` when one importer's output changes, `ImportArtifactFormat::ImportCodeVersion`
  when shared import code changes what it produces (`ImageDecoding`, `TextureCompression`, mesh
  processing, `GltfDocument`), `ImportArtifactFormat::FormatVersion` when an encoding changes, and
  `ImportLibraries` (`ImportPipeline.cpp`) with every vendored stb, cgltf, ufbx, bc7enc_rdo or MikkTSpace
  update.
- **An FBX cluster's `Transform` is geometry-to-bone, not the mesh's world matrix**: a hand-written FBX
  whose clusters stored the mesh matrix put every joint's bind at the origin. ufbx reads `Transform` as
  `geometry_to_bone` and derives `bind_to_world` from `TransformLink`; the importer builds glTF-style inverse
  bind matrices from `bind_to_world` and puts skinned vertices in bind space.
- **"Where a character faces" is not in an FBX file**: its declared front axis is often opposite to the
  model (Blender exports for Unity face -Z after a correct conversion). Compare against a known rig (the
  UAL glTF) rather than trusting the axes; `FlipFacing` is the per-file fix.
- **Exported games read assets from `Game/Assets.mpak`, not from loose files**: game-data readers must go
  through `VirtualFileSystem` (or `ImportContext::ReadFile` in importers); a `FileSystem::ReadText` of an
  asset path works in the editor and fails only in exports. Tests of export output open the archive.
- **Two-channel (BC5) normal maps sample B as 0**: a shader that decodes `xyz * 2 - 1` gets Z = -1 and
  lights the surface from behind. `UnpackNormalMap` (`Include/Surface.hlsli`) rebuilds Z from X and Y; every
  pass and surface shader that reads a normal map must use it.
- **MSVC cannot optimize a target compiled with `/RTC1`** (D8016): an optimized vendored target in Debug
  (bc7enc_rdo) lives in its own directory whose `CMAKE_CXX_FLAGS_DEBUG` drop `/RTC1`, `/Od` and `/Ob0`.
- **"Deterministic" is not "in request order" with random keys**: background import requests kept in a
  `std::map` keyed by asset handle were submitted in handle order, so a test that opened its first file's
  gate first waited forever behind the second. Keep requests in an insertion-ordered vector when the order
  people expect is the order of their calls.
- **A window's screen coordinates are not its back buffer's pixels on HiDPI displays**: `Input.mousePosition`
  and `Screen.width` are in screen coordinates. Anything laid out for the pointer (canvases) is laid out at
  that size and stretched over the viewport (`SceneRendererOptions::UIScreenSize`), never laid out at the
  back buffer's size.
- **Raw pointers from one cache entry to another outlive retirement**: a `GpuMaterial` kept pointing at the
  `GpuSurfaceShader` of a deleted `.hlsl` (the asset version survives removal, so the version check passed)
  and drew with freed programs. A cache that hands out pointers to its own entries revalidates them against
  the live map (`RenderResourceCache::IsMaterialCurrent`), not only against asset versions.
- **dxc reports one error once per program**: a shader compiles to 15 programs, so every message comes 15
  times; diagnostics are deduplicated, and a run whose lines were all duplicates must not fall back to "no
  location found" (raw text). dxc on Windows ends lines with `\r\n`.
- **Headless runs draw only where there is a GPU**: without one they draw nothing and import no shaders, so
  a broken surface shader only fails a test run when something loads it. Self-tests and export tests
  `Assets.Load` their shaders.
- **A long headless test run is slow on a software GPU**: it draws every frame, and lavapipe took most of a second
  for each of Super Jump's (a 25 s run became half an hour). A self-test about gameplay passes
  `--no-graphics`, which excludes `--vk-validation`.
- **Windows treats a zero file time as "unchanged"**: `last_write_time(path, file_time_type())` succeeds and
  changes nothing (FILETIME 0). Tests that mark a file's time set a real one (an hour back).
- **yaml-cpp reads a `Null:` or `~:` key as a null node**, not the string "Null": map keys from user files
  must be checked with `IsScalar()` before `Scalar()`.
- **The HLSL struct `Surface` is `ShadingSurface`**: `Surface` is the user's surface function
  (`Include/Surface.hlsli`); engine shaders name their shading inputs `ShadingSurface`.
- **`git stash` is shared by every worktree of the repository**: a `stash pop` meant for one's own entry
  applied another agent's newer stash (from another worktree) to the wrong branch. Do not stash in a
  shared repository; commit to a work branch or use another worktree, and never pop an entry you did not
  push (`git stash list` shows the branch each came from).
- **Python on Windows writes the ANSI code page by default**: a patch script's `open(path, "w")` wrote `§`
  as one cp1252 byte into a header, and MSVC failed every file including it (C4828). Scripts that write
  sources pass `encoding="utf-8"` (and `newline=""` to keep line ends).
- **`registry.get`/`try_get` find the component's storage in a hash map on every call**: a walk over tens of
  thousands of entities spent most of its time there. Hot loops fetch `registry.storage<T>()` once and use
  `contains`/`get` on it (`RenderScene::Extract`, `Scene::UpdateWorldTransforms`). Iterating a component
  storage itself yields the **components**, not entities: iterate
  `static_cast<const entt::sparse_set&>(*storage)` for the entities.
- **World matrices are cached by their inputs**: `UpdateWorldTransforms` keeps an entity's matrix while its
  local transform, parent and parent matrix are unchanged, so code that writes
  `WorldTransformComponent::Matrix` itself (the animation preview) must call `Invalidate()`, or the written
  matrix survives the next update.
- **`LODGroupComponent::Levels` edited in place needs `MarkLevelsChanged()`**: the renderer keeps every
  group's levels flattened and rebuilds them only when a change it can see touches them (LOD groups added,
  replaced or removed, reparenting, a listed entity created or destroyed: `Scene`'s change log) or a
  group's `LevelsVersion` changes. The reflected setter (scripts, commands, files) and replacing the
  component do it; `group.Levels[0].Renderers.push_back(...)` in C++ does not.
- **A component `RenderScene::Extract` reads must be stamped for hidden LOD renderers**: a renderer a LOD
  group hides leaves the walk early unless its entity is stamped in `m_ExtractsMore` (lights, text, sprites,
  particles, sky, post-processing, and cameras and audio sources for editor icons). A component type added
  to the walk without a stamp is silently skipped on entities in hidden LOD levels; add it to the stamp
  list and to the test "LOD: a hidden renderer's light, text, ... are still extracted".
- **On Vulkan `SV_InstanceID` includes the draw's first instance**: dxc (without
  `-fvk-support-nonzero-base-instance`) maps it to `InstanceIndex`, which counts from `firstInstance`, while
  D3D's counts from 0. Instanced draws therefore keep `startInstanceLocation` at 0 and pass their first
  instance in push constants (`DrawConstants::FirstInstance`), which reads the same on either convention.
- **Input actions read +Y up, raw input does not**: `InputActions.ReadVector2("Move")` and the `Gamepad/LeftY`
  and `Mouse/Delta` controls report up as positive (Unity's Input System), while `Input.GetGamepadAxis` keeps
  GLFW's +Y down and triggers -1..1 (actions: 0..1). Mixing the two flips a game's vertical axis.
- **Input action slots are 1-based in Lua only**: `InputActions.SetBindingOverride("Jump", 1, ...)` is the
  first slot; C++, C#, the `inputActions.*` commands and the overrides file count from 0 (`Player/Jump/0`).
- **Joint signs follow the joint's own entity**: Jolt measures its body 2 relative to body 1, so the joint's
  entity is Jolt's body 2 and the connected body (or the world) body 1 (`JoltSceneJoints.cpp`
  `MakeSettings`). Swapping them flips every hinge angle, slider position and motor direction.
- **Remove constraints before their bodies**: Jolt constraints hold `Body*`. Every path that removes,
  recreates or reshapes a body calls `DetachJointsOfBody` first; a new path that skips it leaves a
  dangling pointer that crashes only later, inside a step.
- **The audio mixer is process-wide**: `AudioMixer` volumes, mutes, solos and effect parameters outlive
  scenes (and tests). Tests that change them restore the defaults (`ScopedMixer` in `AudioMixerTests.cpp`,
  `afterEach` in Lua); the editor reconfigures the mixer when play stops.
- **Detour trusts its tile data**: it indexes with every count and index in a navmesh tile. Navmesh bytes
  reach Detour only through `ValidateNavMeshTile` (`NavMeshData::Deserialize`, `NavMeshQuery::Create`); a new
  way of loading or patching tiles must validate them the same way.
- **Navigation agents move transforms**: a NavMeshAgent writes its entity's transform every frame; on a
  dynamic Rigidbody that teleports the body. Use a kinematic body, or `UpdatePosition = false` with a
  CharacterController moved by the agent's velocity.
- **One `lua_Hook` per thread, and threads copy their creator's**: the instruction budget and the Lua
  debugger share `LuaContext::Hook`; never call `lua_sethook` directly (`LuaContext::SetHookCount` keeps the
  debugger's events), and change the debugger's events on every thread (`LuaInternals::ForEachThread`):
  setting them on the main thread alone missed every coroutine suspended before.
- **Lua turns hooks off on the hooked thread while a hook runs** (`allowhook = 0`): Lua run on that thread
  from the hook (or the stop loop) has no instruction budget and no breakpoints. The debugger evaluates on a
  fresh thread (`LuaDebugger::RunIsolated`) and turns the main thread's hooks back on meanwhile, because
  engine calls (`ProtectedCall`, `ProtectedInvoke`) always run on the main thread and engine code indexes it
  with the protected body's stack positions; never run code on the stopped thread, and never move an engine
  call to another thread.
- **Errors unwind without return hooks**: a step that waits for its frame's return never hears of an error
  that unwound it; check whether the frame is still on the stack at the next line.
- **The UI's command queue runs between frames** (`EditorUI::FlushCommands` at the start of the next update,
  and in the Lua debugger's stop loop), not inside `Draw`: a queued Play, Step or Stop may stop in a script,
  and the stop loop draws whole UI frames. So a UI action that can run game scripts (play controls, undo,
  the quit's play.stop) must `Enqueue`, never `Run`, and nothing may run game scripts from a window event
  (the game cannot stop there). Completions must not call ImGui; a UI test harness frame flushes after
  `Render`.
- **While the game is stopped in the Lua debugger it is frozen mid-frame**: a new command that can run game
  scripts or change the playing scene must be neither `ReadOnly` nor `DebuggerSafe` (the registry then
  answers `DebuggerStopped`), and engine calls into a stopped state are refused by `LuaContext::ProtectedCall`
  unless they only read in an `InspectionScope`.
- **Tests must not reach the player's files**: input binding overrides persist in the user data directory
  like Prefs. The test main, `ScriptingFixture` and `ScopedInputOverrides` redirect them, and `--test` runs of
  the game player use a temporary file; anything new that writes overrides needs one of these.
- **An NVRHI timer query polled too early returns its previous use's values**: `pollTimerQuery` reads the
  query pool without waiting, and until the GPU runs the reset the new command list recorded, the old
  results still count as available. `GpuProfiler` reads a command list's queries only after an event query
  set after its submission says the GPU finished it. NVRHI also reads timestamps as 32 bits (no 64-bit
  flag): devices with fewer valid bits are treated as having no timestamps.
- **The engine records into the profiler during tests**: `Engine::Initialize` installs `EngineProfiling`'s
  counter collector and entity namer, so a test frame gains a `CollectCounters` scope. Tests that check a
  frame's exact contents use `ProfilerTestFixture` (injected clock, engine hooks off, restored after);
  tests of what the engine records use `ProfilerResetScope`.
- **Profiler frames nest**: a frame begun inside another (`profiler.capture` stepping Play frames inside a
  command; `Application::RunNestedFrame`, the editor's frames while the game is stopped in the Lua debugger) is
  recorded as a frame of its own
  (flag `nested`); the outer one continues around it and is published when it ends. Never assume one open
  frame, and keep scope begin/end strictly nested per thread (use `ProfileScope`).
- **A prefab instance is compared with the prefab it last matched, never with the new one**: after a prefab
  changed, a value that differs may be the instance's own or just old. `prefab.apply` collects overrides before
  it writes, and a re-import takes the old asset from `AssetManagerBase::GetReplacedAsset()` while the
  `Reloaded` event runs (`Docs/Design/Prefabs.md`). Undo restores instances and file together, so it must not
  update them again (`EditorContext::ForgetChangedPrefabs`).
- **doctest cannot print `std::string_view` or `Ref<T>` everywhere**: `CHECK(view == "x")` needs `<ostream>`
  (MSVC fails in `__msvc_string_view.hpp`) and `REQUIRE(ref)` on a `shared_ptr<const T>` fails to compile;
  compare `std::string(view)` and `ref.get() != nullptr`.
- **ImGui's "next item" settings go to the very next item**: `SetNextItemOpen`/`SetNextItemWidth` before a
  `Dummy` or a drawn swatch apply to that, not to the tree node after it (the Profiler's hierarchy showed
  open nodes as closed and closed them again every frame). And `ImGui::Indent(0)` indents by the default
  spacing: indent by a depth only when it is above zero.
- **ImGuizmo answers drag queries only inside the dragged gizmo's ID scope**: after `ImGuizmo::PopID()`,
  `GetActiveHandleType()` returns `MT_NONE` and `IsUsing()` false, so the Scene view took every scale drag
  for a move and the scale never changed. Read them before `PopID` (`IsOver()` and `IsUsingAny()` are global).
- **The editor's drag fields type on a single click** (`EditorUI::ConfigureImGui` sets
  `io.ConfigDragClickToInputText`, Unity's behaviour): a harness `Click` on a number starts text input with
  the value selected; scrub with `Drag`. Value sliders are `Widgets::SliderField` (a slider and such a number),
  never a bare `SliderFloat`, which cannot be typed into without Ctrl.
- **`ImGuiInputTextFlags_EnterReturnsTrue` drops numbers confirmed with Tab or a click elsewhere**:
  `InputFloat` applies the typed text when the edit ends, but returns true only for Enter, so Project Settings
  lost those edits. Without the flag it returns true whenever the field is left and reading its shown text
  back changes the value, typed into or not: a stored 1/60 shown as "0.01667" was rewritten (an undo entry, a
  file write) by a click and an Escape. Float text fields use `Widgets::InputNumber`, which reports a change only
  when something was typed (`Widgets::TrackTyping`: the text differs from the one it started with); the same
  tracking keeps FieldDrawer's mixed number and text fields from giving every target the first one's value on an
  Enter without typing.
- **ImGui keeps the last text input's state, per-frame flags included, until another one starts**:
  `GetInputTextState(id)` of a field that stopped typing still says `ValidatedThisFrame` from its last Enter, so
  a later drag of the same field looked like that Enter again. Read the flags only in frames that ran the text
  input (`Widgets::TrackTyping` checks it asked for text input this frame or the last).
- **A field's typed text is lost when its target changes in the frame the typing ends**: ImGui applies it only
  when that field is drawn again, and a Hierarchy click selects (and the Inspector draws the new target) in that
  very frame. The Inspector keeps the target whose field takes text for that frame (`m_TypingTarget`); the
  Project browser commits a rename whose field stopped being drawn (`FinishUndrawnRename`).
- **A slider's empty format turns off its rounding**: `SliderScalar(..., "")` hides the text but stores
  unrounded values (`RoundScalarWithFormat` needs a `%`). `Widgets::SliderField` hides the slider's text with a
  transparent text colour and keeps the format.
- **A UI action that skips its work looks broken**: Component ▸ Animation ▸ Animator "did nothing" on an
  instantiated model, because models with skins or clips already get an Animator and the menu sent
  `component.add` with `ifMissing`, which skipped it without a word. Show such an item checked and disabled
  with a tooltip saying why (`InspectorModel::HasEverywhere`), and send commands for the targets they change
  (with `ifMissing` only for what changes between the click and the queue's run).
- **`editor.batch` reads `${` in every string parameter** as a reference to an earlier step (and `$${` as a
  literal `${`): a batch built from names in files or entities fails, or changes the names, when one holds
  them. Pass such parameters through `JsonUtils::EscapeBatchReferences`.
- **A drop target's `ImGui::SetTooltip` is replaced by the drag source's tooltip when the source draws later in
  the frame** (a tooltip begun inside a drag hides the one before it): the Scene view and the Hierarchy draw
  before the Project browser, so a label they set that way never showed for its drags. Targets report what a
  drop would do with `EditorUI::SetDropFeedback`, and sources draw it in their own tooltip (`DrawDropFeedback`).
- **A press that selects breaks the drag that follows it**: the Project browser selected the pressed tile at
  once, so dragging several selected assets dragged one, and dragging an asset towards a field of the selected
  entity swapped the Inspector to the asset before the drag got there (the same with Hierarchy rows and entity
  fields). Decide every plain press on release, unless it became a drag, which selects nothing (the Hierarchy
  and the Project browser do; Ctrl and Shift still act on the press), and forget a pending press whose release
  the item never saw.
- **An open ImGui popup makes every other window unhoverable, so a press outside it only closes it**: with the
  Inspector's colour picker open, pressing a Project browser tile closed the picker and started no drag (a
  material dragged onto a cube right after a colour change did nothing at all, without a message). A popup
  that stands for a tool window marks itself with `EditorUI::SetClickThroughPopup` every frame it is open:
  the press then closes it (and popups it opened) before anything draws and reaches its target, so it also
  selects or clears the selection where it lands. Menus and list pickers keep ImGui's dismiss-only press, and
  so does a marked popup opened inside another popup. Such a popup's fields must apply what is typed as it is
  typed (`ImGuiItemFlags_LiveEditOnInputScalar`, off by default in ImGui 1.93): the popup never draws again to
  see its field deactivate, so a number typed into the colour picker's R was lost. With live edit, Escape
  re-applies the field's text from before the typing, rounded to its format: keep each field's exact value
  from when its typing starts and put that back (`FieldDrawer::DrawColor`).
