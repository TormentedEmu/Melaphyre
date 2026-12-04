#!/usr/bin/env python3
"""Check or apply the Melaphyre code style (.clang-format) on our C/C++ sources.

    python Scripts/format.py              # check every engine source (default)
    python Scripts/format.py --fix        # rewrite files in place
    python Scripts/format.py --changed    # only files changed versus main (plus untracked ones)

clang-format is taken from $CLANG_FORMAT, PATH, or the Visual Studio LLVM tools. Vendored code
(Melaphyre/vendor) is never touched.
"""

from __future__ import annotations

import argparse
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

import mpbuild

SOURCE_DIRS = [
    "Melaphyre/src",
    "Melaphyre-Editor/src",
    "Melaphyre-Runtime/src",
    "Melaphyre-Cli/src",
    "Melaphyre-Tests/src",
]
EXTENSIONS = {".h", ".hpp", ".inl", ".c", ".cpp"}


def find_clang_format() -> str:
    if os.environ.get("CLANG_FORMAT"):
        return os.environ["CLANG_FORMAT"]
    found = shutil.which("clang-format")
    if found:
        return found
    if platform.system() == "Windows":
        install = mpbuild.find_visual_studio()
        candidate = install / "VC" / "Tools" / "Llvm" / "x64" / "bin" / "clang-format.exe"
        if candidate.is_file():
            return str(candidate)
    mpbuild.fail("clang-format not found: install it or set CLANG_FORMAT")


def all_sources() -> list[Path]:
    files: list[Path] = []
    for directory in SOURCE_DIRS:
        root = mpbuild.ROOT / directory
        if root.is_dir():
            files += [path for path in root.rglob("*") if path.suffix in EXTENSIONS and path.is_file()]
    return sorted(files)


def changed_sources() -> list[Path]:
    def git(*args: str) -> list[str]:
        result = subprocess.run(["git", *args], cwd=mpbuild.ROOT, capture_output=True, text=True, check=False)
        return [line for line in result.stdout.splitlines() if line]

    names = set(git("diff", "--name-only", "main", "--")) | set(git("ls-files", "--others", "--exclude-standard"))
    selected = []
    for name in sorted(names):
        path = mpbuild.ROOT / name
        if path.suffix in EXTENSIONS and path.is_file() and any(name.startswith(d + "/") for d in SOURCE_DIRS):
            selected.append(path)
    return selected


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="report files that need formatting (default)")
    mode.add_argument("--fix", action="store_true", help="format files in place")
    parser.add_argument("--changed", action="store_true", help="only files changed versus main")
    args = parser.parse_args()

    clang_format = find_clang_format()
    files = changed_sources() if args.changed else all_sources()
    if not files:
        print("format: no files to check")
        return 0

    failed: list[Path] = []
    for path in files:
        if args.fix:
            if subprocess.run([clang_format, "-i", "--style=file", str(path)], check=False).returncode != 0:
                failed.append(path)
            continue
        result = subprocess.run([clang_format, "--dry-run", "--Werror", "--style=file", str(path)], capture_output=True, text=True, check=False)
        if result.returncode != 0:
            failed.append(path)
            print(result.stderr.strip()[:2000], file=sys.stderr)

    if failed:
        verb = "could not be formatted" if args.fix else "need formatting (run: python Scripts/format.py --fix)"
        print(f"\n{len(failed)} file(s) {verb}:")
        for path in failed:
            print(f"  {path.relative_to(mpbuild.ROOT).as_posix()}")
        return 1
    print(f"format: {len(files)} file(s) {'formatted' if args.fix else 'clean'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
