#!/usr/bin/env python3
"""Run the built `melaphyre` CLI with the given arguments (stdio passed through unchanged).

    python Scripts/melaphyre.py call editor.info --project Projects/MyGame
    python Scripts/melaphyre.py mcp --root .          # what .mcp.json starts for Claude Code

The CLI starts the editor next to it, so which one runs decides whether games play in a Debug or a
Release editor. Of the CLIs found as build/*/bin/*/melaphyre[.exe], the most recently built one is
taken, or the Release one when it was built from the same engine sources (the build identity); play
tests run several times faster there. Two environment variables choose instead:

    MELAPHYRE_CONFIG=Debug          the newest CLI of that configuration (Debug, Release or Dist)
    MELAPHYRE_CLI=<path>            that executable

This script never writes to stdout itself, so it can front the MCP stdio server.
"""

from __future__ import annotations

import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXECUTABLE = "melaphyre.exe" if os.name == "nt" else "melaphyre"


# The configurations to prefer among builds of the same sources.
PREFERENCE = ("Release", "Dist", "Debug")
IDENTITY = re.compile(r'Identity = "([^"]*)"')


def build_identity(cli: pathlib.Path) -> str | None:
    """The engine sources a CLI was built from (cmake/GenerateBuildInfo.cmake), None when unknown."""
    preset = cli.parent.parent.parent
    header = preset / "generated" / cli.parent.name / "Melaphyre" / "Core" / "BuildIdentity.h"
    try:
        match = IDENTITY.search(header.read_text(encoding="utf-8"))
    except OSError:
        return None
    return match.group(1) if match and not match.group(1).endswith("+unknown") else None


def find_cli(root: pathlib.Path = ROOT) -> pathlib.Path | None:
    override = os.environ.get("MELAPHYRE_CLI")
    if override:
        return pathlib.Path(override)
    candidates = [path for path in root.glob(f"build/*/bin/*/{EXECUTABLE}") if path.is_file()]
    configuration = os.environ.get("MELAPHYRE_CONFIG")
    if configuration:
        candidates = [path for path in candidates if path.parent.name.lower() == configuration.lower()]
    if not candidates:
        return None
    newest = max(candidates, key=lambda path: path.stat().st_mtime)
    identity = build_identity(newest)
    if configuration or identity is None:
        return newest
    same = [path for path in candidates if path.parent.parent == newest.parent.parent and build_identity(path) == identity]
    return min(same, key=lambda path: PREFERENCE.index(path.parent.name) if path.parent.name in PREFERENCE else len(PREFERENCE))


def main() -> int:
    cli = find_cli()
    if cli is None or not cli.is_file():
        configuration = os.environ.get("MELAPHYRE_CONFIG")
        wanted = f" --config {configuration}" if configuration else ""
        print(f"melaphyre: the CLI is not built. Run: python Scripts/build.py{wanted}", file=sys.stderr)
        return 1
    try:
        # subprocess.call, not os.exec*: on Windows exec spawns a new process and returns at once,
        # which an MCP client would take for the server exiting.
        return subprocess.call([str(cli), *sys.argv[1:]])
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
