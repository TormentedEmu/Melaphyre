#!/usr/bin/env python3
"""Run the newest built `melaphyre` CLI with the given arguments (stdio passed through unchanged).

    python Scripts/melaphyre.py call editor.info --project Projects/MyGame
    python Scripts/melaphyre.py mcp --root .          # what .mcp.json starts for Claude Code

The CLI is found as build/*/bin/*/melaphyre[.exe] (the most recently built one), or through the
MELAPHYRE_CLI environment variable. This script never writes to stdout itself, so it can front the
MCP stdio server.
"""

from __future__ import annotations

import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXECUTABLE = "melaphyre.exe" if os.name == "nt" else "melaphyre"


def find_cli() -> pathlib.Path | None:
    override = os.environ.get("MELAPHYRE_CLI")
    if override:
        return pathlib.Path(override)
    candidates = [path for path in ROOT.glob(f"build/*/bin/*/{EXECUTABLE}") if path.is_file()]
    return max(candidates, key=lambda path: path.stat().st_mtime) if candidates else None


def main() -> int:
    cli = find_cli()
    if cli is None or not cli.is_file():
        print("melaphyre: the CLI is not built. Run: python Scripts/build.py", file=sys.stderr)
        return 1
    try:
        # subprocess.call, not os.exec*: on Windows exec spawns a new process and returns at once,
        # which an MCP client would take for the server exiting.
        return subprocess.call([str(cli), *sys.argv[1:]])
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
