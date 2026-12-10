#!/usr/bin/env python3
"""Build and run every Melaphyre test suite.

    python Scripts/test.py                          # Debug: build, unit, C#, GPU, smoke, FeatureTest, format
    python Scripts/test.py --config Release
    python Scripts/test.py --filter "Math*"         # doctest test-case filter
    python Scripts/test.py --no-build --no-format
    python Scripts/test.py --no-gpu                 # skip the GPU suite
    python Scripts/test.py --windowed               # also open windows: windowed app runs, GPU window test
    python Scripts/test.py --list                   # list the suites and test cases
    python Scripts/test.py --asan                   # the AddressSanitizer build (build/<preset>-asan)

Suites run in order and the script exits non-zero when any of them fails. A suite that cannot run on
this machine (the GPU suite without a Vulkan device, the C# plugin suites without .NET support) is
reported as SKIP, not as PASS. The FeatureTest suites run Projects/FeatureTest with the game player
(`--test --headless --api-coverage`: the exit code is the number of failures) and export it and run
the exported game. The sample games suite runs the in-game self-tests of the games in Projects/ that
were made with the editor's tools (Prismfall, SuperJump, AnimationDemo, UIDemo, GameplayDemo, and NetArena's server and client
through Melaphyre-Tests' SampleGames suite), so they double as engine regression tests.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import threading
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Optional

import mpbuild

# Printed by Melaphyre-Tests when the GPU suite cannot run here (see Melaphyre-Tests/src/TestMain.cpp).
GPU_SKIPPED_MARKER = "[GPU] SKIPPED"
# Printed by Melaphyre-Tests when the engine was built without C# plugin support.
DOTNET_SKIPPED_MARKER = "[DotNet] SKIPPED"
# Logged when a graphics device with validation is destroyed (Platform/Vulkan/VulkanGraphicsDevice.cpp).
VALIDATION_SUMMARY = re.compile(r"Graphics validation: (\d+) message")
# doctest's summary when a filter left no test case to run (a skipped test).
NO_TEST_CASES = re.compile(r"test cases: +0 ")
FEATURE_TEST_PROJECT = mpbuild.ROOT / "Projects" / "FeatureTest" / "FeatureTest.mproj"
# Sample games with an in-game self-test: (name, project file, game player arguments after --project).
# The exit code of a `--test` run is the number of failures.
SAMPLE_GAMES = [
    ("Prismfall", mpbuild.ROOT / "Projects" / "Prismfall" / "Prismfall.mproj", ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]),
    # A run through the whole level (some 2,800 frames): without graphics, which a software GPU would draw for half an hour.
    ("SuperJump", mpbuild.ROOT / "Projects" / "SuperJump" / "Super Jump.mproj", ["--test", "--headless", "--no-graphics", "--scene", "Assets/Scenes/SelfTest.scene"]),
    ("AnimationDemo", mpbuild.ROOT / "Projects" / "AnimationDemo" / "AnimationDemo.mproj", ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]),
    ("UIDemo", mpbuild.ROOT / "Projects" / "UIDemo" / "UIDemo.mproj", ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]),
    ("EffectsDemo", mpbuild.ROOT / "Projects" / "EffectsDemo" / "EffectsDemo.mproj", ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]),
    ("ShaderShowcase", mpbuild.ROOT / "Projects" / "ShaderShowcase" / "ShaderShowcase.mproj", ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]),
    ("InstancingDemo", mpbuild.ROOT / "Projects" / "InstancingDemo" / "InstancingDemo.mproj", ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]),
    ("GameplayDemo", mpbuild.ROOT / "Projects" / "GameplayDemo" / "GameplayDemo.mproj", ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]),
]


@dataclass
class Context:
    preset: str
    config: str
    filter: str | None
    gpu: bool
    windowed: bool
    list_only: bool
    asan: bool = False

    @property
    def bin_dir(self) -> Path:
        return mpbuild.binary_directory(self.preset, self.config, self.asan)

    def executable(self, name: str) -> Path:
        suffix = ".exe" if sys.platform == "win32" else ""
        return self.bin_dir / f"{name}{suffix}"


def run_captured(command: list[str], cwd: Path, timeout: float | None = None) -> tuple[int, str]:
    """Runs a command, echoing its output while keeping a copy. Returns (exit code, output); a run
    that exceeds `timeout` seconds is killed and reported as exit code -1."""
    print("> " + " ".join(f'"{part}"' if " " in part else part for part in command), flush=True)
    process = subprocess.Popen(command, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, encoding="utf-8", errors="replace")
    lines: list[str] = []

    def echo() -> None:
        assert process.stdout is not None
        for line in process.stdout:
            print(line, end="", flush=True)
            lines.append(line)

    # A reader thread, so a hung process cannot block the timeout.
    reader = threading.Thread(target=echo, daemon=True)
    reader.start()
    try:
        code = process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        print(f"timed out after {timeout} s", file=sys.stderr)
        code = -1
    reader.join()
    return code, "".join(lines)


def validation_failures(output: str) -> list[int]:
    """The non-zero validation message counts reported in an application's log output."""
    return [int(count) for count in VALIDATION_SUMMARY.findall(output) if int(count) != 0]


def test_executable(context: Context) -> Path | None:
    executable = context.executable("Melaphyre-Tests")
    if not executable.is_file():
        print(f"missing {executable}: build first", file=sys.stderr)
        return None
    return executable


def run_unit_tests(context: Context) -> Optional[bool]:
    executable = test_executable(context)
    if not executable:
        return False
    command = [str(executable), "--test-suite-exclude=GPU*,DotNet*,FeatureTest*,SampleGames*"]
    if context.list_only:
        command.append("--list-test-cases")
    if context.filter:
        command.append(f"--test-case={context.filter}")
    return mpbuild.run(command, cwd=context.bin_dir) == 0


def run_dotnet_tests(context: Context) -> Optional[bool]:
    """The C# plugin tests: one .NET runtime per process, skipped when the build has no .NET support."""
    executable = test_executable(context)
    if not executable:
        return False
    command = [str(executable), "--test-suite=DotNet*"]
    if context.list_only:
        command.append("--list-test-cases")
    if context.filter:
        command.append(f"--test-case={context.filter}")
    code, output = run_captured(command, context.bin_dir, timeout=900)
    if code == 0 and DOTNET_SKIPPED_MARKER in output:
        return None
    return code == 0


def run_gpu_tests(context: Context) -> Optional[bool]:
    if not context.gpu:
        return None
    executable = test_executable(context)
    if not executable:
        return False
    command = [str(executable), "--test-suite=GPU*"]
    if context.list_only:
        command.append("--list-test-cases")
    if context.filter:
        command.append(f"--test-case={context.filter}")
    if context.windowed:
        command.append("--no-skip")  # the GPU-Window tests open a window
    code, output = run_captured(command, context.bin_dir)
    if code == 0 and GPU_SKIPPED_MARKER in output:
        return None
    return code == 0


def run_smoke_tests(context: Context) -> Optional[bool]:
    if context.list_only or context.filter:
        return True
    ok = True
    runs = [["--headless", "--frames", "5"]]
    if context.windowed:
        runs.append(["--frames", "120"])
    # The runtime needs a game: without one it shows the renderer's demo scene (the FeatureTest suites run
    # real projects).
    executables = {"Melaphyre-Runtime": ["--demo-scene"], "Melaphyre-Editor": []}
    for name, extra in executables.items():
        executable = context.executable(name)
        if not executable.is_file():
            continue
        for arguments in runs:
            # Validation in every configuration: a run that reports validation messages fails.
            code, output = run_captured([str(executable), *extra, *arguments, "--vk-validation"], context.bin_dir, timeout=300)
            failures = validation_failures(output)
            if code != 0 or failures:
                reason = f"exit code {code}" if code != 0 else f"{failures[0]} validation message(s)"
                print(f"{name} {' '.join(arguments)} failed: {reason}", file=sys.stderr)
                ok = False
    cli = context.executable("melaphyre")
    if cli.is_file():
        result = subprocess.run([str(cli), "--version"], capture_output=True, text=True, check=False)
        if result.returncode != 0 or not result.stdout.startswith("melaphyre "):
            print(f"melaphyre --version failed: {result.stdout}{result.stderr}", file=sys.stderr)
            ok = False
    return ok


def has_dotnet_support(context: Context) -> bool:
    """Builds with C# plugin support stage Melaphyre.ScriptCore next to the executables."""
    return (context.bin_dir / "DotNet" / "Melaphyre.ScriptCore.dll").is_file()


def run_feature_test(context: Context) -> Optional[bool]:
    """Projects/FeatureTest in the game player: the exit code is the number of failed tests (script
    faults, engine errors and unused Lua API included). Without .NET support it runs without its plugin."""
    if context.list_only or context.filter:
        return True
    runtime = context.executable("Melaphyre-Runtime")
    if not runtime.is_file():
        print(f"missing {runtime}: build first", file=sys.stderr)
        return False
    command = [str(runtime), "--project", str(FEATURE_TEST_PROJECT), "--test", "--headless", "--api-coverage", "--vk-validation"]
    if not has_dotnet_support(context):
        command.append("--no-plugins")
    code, output = run_captured(command, context.bin_dir, timeout=900)
    failures = validation_failures(output)
    if code != 0 or failures:
        print(f"FeatureTest failed: {'exit code ' + str(code) if code != 0 else str(failures[0]) + ' validation message(s)'}", file=sys.stderr)
        return False
    return True


def run_feature_test_export(context: Context) -> Optional[bool]:
    """Exports Projects/FeatureTest and runs the exported game (Melaphyre-Tests' FeatureTest suite);
    skipped without .NET support (the export builds the project's C# plugin)."""
    if context.list_only or context.filter:
        return True
    executable = test_executable(context)
    if not executable:
        return False
    code, output = run_captured([str(executable), "--test-suite=FeatureTest*"], context.bin_dir, timeout=900)
    if code == 0 and NO_TEST_CASES.search(output):
        return None
    return code == 0


def run_sample_games(context: Context) -> Optional[bool]:
    """The sample games' self-tests in the game player (a scene of their own that quits with the number
    of failures); validation messages fail them like the FeatureTest. NetArena's self-test, a server and
    a client in two processes, is Melaphyre-Tests' SampleGames suite."""
    if context.list_only or context.filter:
        return True
    runtime = context.executable("Melaphyre-Runtime")
    if not runtime.is_file():
        print(f"missing {runtime}: build first", file=sys.stderr)
        return False
    ok = True
    for name, project, arguments in SAMPLE_GAMES:
        command = [str(runtime), "--project", str(project), *arguments]
        if "--no-graphics" not in arguments:
            command.append("--vk-validation")
        if not has_dotnet_support(context):
            command.append("--no-plugins")
        code, output = run_captured(command, context.bin_dir, timeout=900)
        failures = validation_failures(output)
        if code != 0 or failures:
            print(f"{name} self-test failed: {'exit code ' + str(code) if code != 0 else str(failures[0]) + ' validation message(s)'}", file=sys.stderr)
            ok = False
    # Games whose self-test needs two game players at once (NetArena: a server and a client) run from
    # Melaphyre-Tests, which reserves a port and starts both.
    executable = test_executable(context)
    if not executable:
        return False
    code, _ = run_captured([str(executable), "--test-suite=SampleGames*"], context.bin_dir, timeout=900)
    if code != 0:
        print(f"the SampleGames suite (NetArena) failed: exit code {code}", file=sys.stderr)
        ok = False
    return ok


def run_format_check(context: Context) -> Optional[bool]:
    if context.list_only:
        return True
    return mpbuild.run([sys.executable, str(mpbuild.ROOT / "Scripts" / "format.py"), "--check"]) == 0


@dataclass
class Suite:
    name: str
    # True: passed, False: failed, None: skipped (cannot run on this machine or disabled).
    run: Callable[[Context], Optional[bool]]
    needs_build: bool = True


SUITES = [
    Suite("unit tests", run_unit_tests),
    Suite("C# plugin tests", run_dotnet_tests),
    Suite("GPU tests", run_gpu_tests),
    Suite("executable smoke tests", run_smoke_tests),
    Suite("FeatureTest", run_feature_test),
    Suite("FeatureTest export", run_feature_test_export),
    Suite("Sample games", run_sample_games),
    Suite("format check", run_format_check, needs_build=False),
]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--config", default="Debug", choices=mpbuild.CONFIGS)
    parser.add_argument("--preset", default=None)
    parser.add_argument("--filter", default=None, help="doctest test-case filter (wildcards allowed)")
    parser.add_argument("--no-build", action="store_true", help="skip the build step")
    parser.add_argument("--no-format", action="store_true", help="skip the clang-format check")
    parser.add_argument("--no-gpu", action="store_true", help="skip GPU test suites")
    parser.add_argument("--windowed", action="store_true", help="also run tests that open windows (needs a desktop session)")
    parser.add_argument("--list", action="store_true", help="list test cases instead of running them")
    parser.add_argument("--asan", action="store_true", help="build and test the AddressSanitizer build (opt-in; see the build-and-test skill)")
    args = parser.parse_args()

    context = Context(args.preset or mpbuild.host_preset(), args.config, args.filter, not args.no_gpu, args.windowed, args.list, args.asan)
    if not args.no_build:
        mpbuild.configure(context.preset, asan=context.asan)
        mpbuild.build(context.preset, context.config, asan=context.asan)

    results: list[tuple[str, Optional[bool], float]] = []
    for suite in SUITES:
        if args.no_format and suite.run is run_format_check:
            continue
        print(f"\n=== {suite.name} ===", flush=True)
        start = time.monotonic()
        outcome = suite.run(context)
        results.append((suite.name, outcome, time.monotonic() - start))

    print("\n=== Summary ===")
    for name, outcome, seconds in results:
        label = "SKIP" if outcome is None else "PASS" if outcome else "FAIL"
        print(f"  {label}  {name} ({seconds:.1f} s)")
    failed = [name for name, outcome, _ in results if outcome is False]
    if failed:
        print(f"\n{len(failed)} suite(s) failed: {', '.join(failed)}")
        return 1
    skipped = [name for name, outcome, _ in results if outcome is None]
    print("\nAll suites passed." if not skipped else f"\nAll suites passed ({len(skipped)} skipped: {', '.join(skipped)}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
