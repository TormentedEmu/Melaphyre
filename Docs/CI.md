# Continuous integration

Three GitHub Actions workflows in `.github/workflows/` build Melaphyre and run `Scripts/test.py`, the
same script you run locally. They use only GitHub's own actions (`actions/checkout`,
`actions/setup-python`, `actions/setup-dotnet`, `actions/cache`) and no secrets.

| Workflow | Runner | Runs on | What it does | Billing rate |
|----------|--------|---------|--------------|--------------|
| **Linux** (`linux.yml`) | `ubuntu-latest`, GCC | every push to `main`, every pull request, or by hand | Debug build, then every suite: unit, C# plugins, GPU (on Mesa's lavapipe, required), smoke tests, FeatureTest and its export, Prismfall's self-test, format check | 1× |
| **Windows** (`windows.yml`) | `windows-latest`, MSVC | by hand | Debug build, then every suite except the format check; the GPU suites report SKIP (no GPU on the runner) | 2× |
| **macOS** (`macos.yml`) | `macos-latest` (Apple Silicon), Apple Clang | by hand | configures and compiles everything it can (`--keep-going`: every compile error in one run), then runs the suites and reports them in the job summary without failing the job | 10× |

A newer run on the same branch or pull request cancels the one it supersedes. Pushes that change only
documentation no test reads (Markdown files other than `Docs/EditorCommands.md` and
`Docs/ScriptingAPI.md`, `LICENSE`, `.claude/`) do not start the Linux workflow.

## Running a workflow

- **Linux** starts by itself. To run it on another branch: GitHub ▸ **Actions** ▸ **Linux** ▸ **Run
  workflow**, pick the branch.
- **Windows** and **macOS**: GitHub ▸ **Actions** ▸ the workflow ▸ **Run workflow**, pick the branch.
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
  suites cannot silently skip. Windows runners have no Vulkan device or loader, so those suites skip
  there; macOS runners have no GPU either.

## Caching

The Linux job keeps a **ccache** of compiled objects (`actions/cache`, up to 2 GB): restored from the
newest cache of the branch (pull requests also see `main`'s), saved right after the build so a failing
test does not lose it. Precompiled headers are switched off there (`CMAKE_DISABLE_PRECOMPILE_HEADERS`)
so that every file can be cached; each source still includes `mppch.h` first. A warm cache turns the
build from the longest step into a few minutes.

Windows and macOS keep no cache: they run rarely, and GitHub evicts caches that are not used for 7
days, so each run would pay for uploading a cache that the next run no longer finds.

## Cost

The repository is private, so runs use the account's included Actions minutes (2,000 a month on GitHub
Free, 3,000 on Pro or Team), with Windows minutes counted twice and macOS minutes ten times. Rough
figures for the standard hosted runners (2 to 4 cores; the first runs will show the real numbers):

| Workflow | Duration per run | Counted minutes per run | Per month |
|----------|------------------|-------------------------|-----------|
| Linux | 20–30 min (40–50 with a cold cache) | 20–50 | depends on pushes and pull requests: about 25 per push |
| Windows | 60–90 min | 120–180 | only the runs started by hand (weekly would be 500–800) |
| macOS | 35–60 min | 350–600 | only the runs started by hand (weekly would be 1,400–2,400) |

That is why Windows and macOS run only when started by hand: a weekly macOS run alone would use most
of a Free plan's minutes. To run one on a schedule anyway, add a `schedule:` trigger under `on:` in
its workflow, for example monthly (`cron: "0 6 1 * *"`) or weekly on Mondays (`cron: "0 6 * * 1"`):

```yaml
on:
  workflow_dispatch:
  schedule:
    - cron: "0 6 1 * *" # the 1st of every month, 06:00 UTC
```

Every job has a timeout (Linux 120, Windows 150, macOS 90 minutes), so a hung run cannot burn more than that. See
GitHub's page *About billing for GitHub Actions* for the current rates.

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
