# AGENTS.md — Melaphyre

Melaphyre is a production-grade, Unity-style 3D game engine (C++20, CMake, Vulkan via NVRHI,
GLFW, glm, EnTT, Jolt, miniaudio, Lua/sol2, C# plugins). This file holds the working rules for
every human and AI developer. Read it fully before changing anything.

- Requirements: [`GameEngineDoc.md`](GameEngineDoc.md)
- Architecture (the contract): [`Docs/Architecture.md`](Docs/Architecture.md)
- Status and phases: [`Docs/Roadmap.md`](Docs/Roadmap.md)
- Third-party code: [`Melaphyre/vendor/README.md`](Melaphyre/vendor/README.md)

## Hard rules

1. **Work only inside this repository** (`J:/MyGameEngine`). Do not read, copy or use other code
   on this computer as a reference. Upstream documentation on the internet is fine.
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
the Vulkan SDK (dxc, validation layers). Optional: .NET SDK 8+ (C# plugins).

```sh
python Scripts/build.py                  # configure + build Debug (default preset for this OS)
python Scripts/build.py --config Release
python Scripts/test.py                   # build + all tests (unit, GPU, Lua API, FeatureTest, format)
python Scripts/format.py --check         # clang-format check of changed engine sources (--fix to apply)
```

Binaries land in `build/<preset>/bin/<Config>/`. The build scripts locate MSVC through
`vswhere` on Windows, so they work from any shell. (The exact commands are kept current by
whoever changes the build; see the `build-and-test` skill.)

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
  significant functions; GPU work batched per pass.

## Testing rules

- Framework: doctest (`Melaphyre-Tests/`), one folder per module, registered with CTest.
- Tests are deterministic: fixed timesteps, seeded randomness, no sleeps, no order dependence.
- GPU tests use the headless device with validation layers and **fail on any validation
  message**; without a Vulkan device they are reported as skipped.
- Scripting: every bound Lua function/property has a test in `Melaphyre-Tests/Lua/`; the
  coverage test enforces it.
- Components: every user-facing component appears in `Projects/FeatureTest`; a test enforces it.
- Editor: commands are tested through the `CommandRegistry`, including undo/redo.
- Run `python Scripts/test.py` before every commit and paste the summary in the commit body.

## Git workflow

- `main` always builds and passes every test. Work happens on `feature/<topic>` branches.
- Parallel work uses worktrees: `git worktree add .worktrees/<topic> -b feature/<topic>`.
  Each worktree has its own `build/`. Remove finished worktrees with `git worktree remove`.
- Commit message: `Module: Imperative summary` (≤ 72 chars), a blank line, then what and why,
  then the test summary. End with the `Co-Authored-By` trailer your tooling requires.
- After committing: `git push origin <branch>`. Merge reviewed branches into `main`
  (`git merge --no-ff`), re-run the full tests on `main`, then `git push origin main`.
- The remote `origin` is the bare repository `Remote/Melaphyre.git` inside this folder.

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
| `lua-api` | extend or change the Lua scripting API with docs, annotations and coverage tests |
| `renderer` | add a render pass or shader; render tests |
| `editor-control` | drive the editor over CLI / JSON-RPC / MCP / headless batch |
| `make-a-game` | build a complete game through the editor tools (scenes, scripts, play-testing, export) |
| `csharp-plugins` | write, build and debug C# plugins |
| `export-game` | produce and verify a distributable build |

## Known gotchas

(Append concrete lessons here as they are learned: symptom → cause → fix.)
