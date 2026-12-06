# Continuous integration

Three GitHub Actions workflows in `.github/workflows/` build Melaphyre and run `Scripts/test.py`, the
same script you run locally. They use only GitHub's own actions (`actions/checkout`,
`actions/setup-python`, `actions/setup-dotnet`, `actions/cache`) and no secrets, so pull requests from
forks run them safely (with a read-only token).

| Workflow | Runner | Runs on | What it does |
|----------|--------|---------|--------------|
| **Linux** (`linux.yml`) | `ubuntu-latest`, GCC | every push to `main`, every pull request, or by hand | Debug build, `Scripts/check_symbols.py` (no name defined twice in the libraries), then every suite: unit, C# plugins, GPU (on Mesa's lavapipe, required), smoke tests, FeatureTest and its export, the sample games' self-tests, format check |
| **Windows** (`windows.yml`) | `windows-latest`, MSVC | every push to `main`, every pull request, Mondays 05:00 UTC, or by hand | Debug build, then every suite except the format check; the GPU suites report SKIP (the runner has a Vulkan loader but no driver) |
| **macOS** (`macos.yml`) | `macos-latest` (Apple Silicon), Apple Clang | Mondays 06:00 UTC, or by hand | configures and compiles everything it can (`--keep-going`: every compile error in one run), runs `Scripts/check_symbols.py`, runs diagnostics while macOS is unsupported (the Base64 test under lldb: the throwing call's stack, and every thread's stack if it hangs; the other unit tests with per-test durations), then runs the suites (15-minute limit) and reports them in the job summary without failing the job |

A newer run on the same branch or pull request cancels the one it supersedes. Pushes that change only
documentation no test reads (Markdown files other than `Docs/EditorCommands.md` and
`Docs/ScriptingAPI.md`, `LICENSE`, `.claude/`) do not start the Linux or Windows workflow.

## Running a workflow

- **Linux** and **Windows** start by themselves. To run one on another branch: GitHub ▸ **Actions** ▸
  the workflow ▸ **Run workflow**, pick the branch.
- **macOS**: GitHub ▸ **Actions** ▸ **macOS** ▸ **Run workflow**, pick the branch.
  With the GitHub CLI: `gh workflow run windows.yml --ref <branch>` (or `macos.yml`, `linux.yml`), then
  `gh run watch`.
- Every run writes the summary of `Scripts/test.py` (one PASS/FAIL/SKIP line per suite) to its job
  summary page; the full output is in the **Test** step's log.

## What each one needs, and why

- **dxc** (HLSL to SPIR-V) is not an Ubuntu package and Microsoft publishes no macOS build. Linux and
  Windows download Microsoft's DirectXShaderCompiler release `v1.9.2609` (pinned, checked against the
  release's SHA-256) and pass it as `MP_DXC_EXECUTABLE`; on Windows that matters, because the Visual
  Studio environment puts the Windows SDK's dxc (no SPIR-V) on `PATH`. macOS installs the LunarG
  Vulkan SDK `1.4.363.1`, which includes dxc (a 400 MB download). To move to a newer dxc, change
  `DXC_RELEASE`, `DXC_ARCHIVE` and `DXC_SHA256` together (the checksum is on the release page, or
  `gh api repos/microsoft/DirectXShaderCompiler/releases/tags/<tag> --jq '.assets[] | .name + " " + .digest'`).
- **clang-format**: `.clang-format` uses options that Ubuntu's clang-format 18 does not know, so the
  Linux job installs clang-format `22.1.3` from PyPI, the version the sources are formatted with. The
  format check only runs there (`--no-format` on Windows and macOS).
- **.NET 10 SDK** through `actions/setup-dotnet` (the minimum the C# plugins need), so the C# plugin
  suite and the FeatureTest export run.
- **Vulkan on Linux**: `mesa-vulkan-drivers` (lavapipe, a software Vulkan device) and
  `vulkan-validationlayers`. `MP_GPU_TESTS=require` makes a missing device a failure, so the GPU
  suites cannot silently skip. Windows runners have a Vulkan loader but no driver and no validation
  layer, so the GPU suites skip there: a device creation that fails for want of the layer is tried
  again without it, and only a machine that has a GPU but lacks the layer fails as a broken setup.
  macOS runners have no GPU either.

## Caching

The Linux job keeps a **ccache** of compiled objects (`actions/cache`, up to 2 GB): restored from the
newest cache of the branch (pull requests also see `main`'s), saved right after the build so a failing
test does not lose it. Precompiled headers are switched off there (`CMAKE_DISABLE_PRECOMPILE_HEADERS`)
so that every file can be cached; each source still includes `mppch.h` first. A warm cache turns the
build from the longest step into a few minutes.

Windows and macOS keep no cache: they run weekly, and GitHub evicts caches that are not used for 7
days, so the next run would rarely find one.

## Runner time

The repository is public, and GitHub's standard hosted runners are free for public repositories, so
no run uses Actions minutes. Durations on those runners:

| Workflow | Duration per run (measured) |
|----------|-----------------------------|
| Linux | 29 min with a cold compiler cache (build 23 min, tests 5 min); less with a warm one |
| Windows | 11 min (build 9 min with precompiled headers, tests 1 min) |
| macOS | 7 min: the first run stopped at its first compile errors after 5 min of building |

Windows is quick enough to run on every push and pull request; its weekly run covers runner image
changes in weeks without pushes. macOS runs weekly and by hand while it is unsupported, because its
expected failures would mark every push red; once it builds and passes, give it the `push:` and
`pull_request:` triggers of `linux.yml`.

If the repository becomes private again, runs use the account's included minutes (2,000 a month on
GitHub Free), with Windows minutes counted twice and macOS minutes ten times: a weekly macOS run alone
would use most of them, so delete the `schedule:` blocks and keep Windows to the runs it needs then. Every job has a timeout (Linux 120,
Windows 150, macOS 90 minutes), so a hung run cannot run longer than that.

## When a run fails

- **Build**: the compiler errors are in the **Build** step; reproduce with `python Scripts/build.py`
  (Linux: the same `ubuntu-latest` packages, see AGENTS.md "Linux"). On macOS the build goes on past
  errors, so the log lists all of them.
- **A test suite**: the **Test** step shows doctest's `file(line): ERROR:` lines or the runtime's
  `FAIL ...` lines; reproduce locally with `python Scripts/test.py --no-build` (the `build-and-test`
  skill explains each suite).
- **GPU suites on Linux** run on lavapipe with Ubuntu's validation layers, which can be older than a
  local Vulkan SDK's: a validation message that only CI reports usually means the code relies on
  behaviour newer layers stopped flagging (or the old layer has a false positive); read the printed
  message before changing anything.
