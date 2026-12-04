#!/usr/bin/env python3
"""Build and run every Melaphyre test suite.

    python Scripts/test.py                          # Debug: build, unit tests, format check
    python Scripts/test.py --config Release
    python Scripts/test.py --filter "Math*"         # doctest test-case filter
    python Scripts/test.py --no-build --no-format
    python Scripts/test.py --list                   # list the suites and test cases

Suites run in order and the script exits non-zero when any of them fails. Later phases add suites
(GPU tests, Lua API tests, the FeatureTest project) to SUITES.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

import mpbuild


@dataclass
class Context:
    preset: str
    config: str
    filter: str | None
    gpu: bool
    list_only: bool

    @property
    def bin_dir(self) -> Path:
        return mpbuild.binary_directory(self.preset, self.config)

    def executable(self, name: str) -> Path:
        suffix = ".exe" if sys.platform == "win32" else ""
        return self.bin_dir / f"{name}{suffix}"


def run_unit_tests(context: Context) -> bool:
    executable = context.executable("Melaphyre-Tests")
    if not executable.is_file():
        print(f"missing {executable}: build first", file=sys.stderr)
        return False
    command = [str(executable)]
    if context.list_only:
        command.append("--list-test-cases")
    if context.filter:
        command.append(f"--test-case={context.filter}")
    if not context.gpu:
        command.append("--test-suite-exclude=GPU*")
    return mpbuild.run(command, cwd=context.bin_dir) == 0


def run_smoke_tests(context: Context) -> bool:
    if context.list_only or context.filter:
        return True
    ok = True
    for name in ("Melaphyre-Runtime", "Melaphyre-Editor"):
        executable = context.executable(name)
        if not executable.is_file():
            continue
        if mpbuild.run([str(executable), "--headless", "--frames", "5"], cwd=context.bin_dir) != 0:
            print(f"{name} --headless --frames 5 failed", file=sys.stderr)
            ok = False
    cli = context.executable("melaphyre")
    if cli.is_file():
        result = subprocess.run([str(cli), "--version"], capture_output=True, text=True, check=False)
        if result.returncode != 0 or not result.stdout.startswith("melaphyre "):
            print(f"melaphyre --version failed: {result.stdout}{result.stderr}", file=sys.stderr)
            ok = False
    return ok


def run_format_check(context: Context) -> bool:
    if context.list_only:
        return True
    return mpbuild.run([sys.executable, str(mpbuild.ROOT / "Scripts" / "format.py"), "--check"]) == 0


@dataclass
class Suite:
    name: str
    run: Callable[[Context], bool]
    needs_build: bool = True


SUITES = [
    Suite("unit tests", run_unit_tests),
    Suite("executable smoke tests", run_smoke_tests),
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
    parser.add_argument("--list", action="store_true", help="list test cases instead of running them")
    args = parser.parse_args()

    context = Context(args.preset or mpbuild.host_preset(), args.config, args.filter, not args.no_gpu, args.list)
    if not args.no_build:
        mpbuild.configure(context.preset)
        mpbuild.build(context.preset, context.config)

    results: list[tuple[str, bool, float]] = []
    for suite in SUITES:
        if args.no_format and suite.run is run_format_check:
            continue
        print(f"\n=== {suite.name} ===", flush=True)
        start = time.monotonic()
        ok = suite.run(context)
        results.append((suite.name, ok, time.monotonic() - start))

    print("\n=== Summary ===")
    for name, ok, seconds in results:
        print(f"  {'PASS' if ok else 'FAIL'}  {name} ({seconds:.1f} s)")
    failed = [name for name, ok, _ in results if not ok]
    if failed:
        print(f"\n{len(failed)} suite(s) failed: {', '.join(failed)}")
        return 1
    print("\nAll suites passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
