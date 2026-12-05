"""Shared helpers for Melaphyre's build scripts (build.py, test.py, format.py).

Finds the toolchain, imports the MSVC developer environment on Windows, and runs CMake with the
preset that matches the host. Standard library only.
"""

from __future__ import annotations

import json
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CONFIGS = ("Debug", "Release", "Dist")

_msvc_environment: dict[str, str] | None = None


def fail(message: str) -> "NoReturn":  # type: ignore[name-defined]
    print(f"error: {message}", file=sys.stderr)
    sys.exit(1)


def host_preset() -> str:
    system = platform.system()
    if system == "Windows":
        return "windows-msvc"
    if system == "Darwin":
        return "macos-clang"
    if system == "Linux":
        return "linux-gcc" if shutil.which("g++") else "linux-clang"
    fail(f"unsupported host system '{system}'")


def find_visual_studio() -> Path:
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        fail("vswhere.exe not found: install Visual Studio 2022 or newer with the C++ workload")
    output = subprocess.run(
        [str(vswhere), "-latest", "-prerelease", "-products", "*",
         "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
         "-format", "json", "-utf8"],
        capture_output=True, text=True, encoding="utf-8", check=False)
    instances = json.loads(output.stdout or "[]")
    if not instances:
        fail("no Visual Studio installation with the C++ x64 tools was found")
    return Path(instances[0]["installationPath"])


def msvc_environment() -> dict[str, str]:
    """The environment of a VS x64 developer prompt (cached for the process)."""
    global _msvc_environment
    if _msvc_environment is not None:
        return _msvc_environment

    if os.environ.get("VSCMD_ARG_TGT_ARCH") == "x64" and shutil.which("cl"):
        _msvc_environment = dict(os.environ)
        return _msvc_environment

    install = find_visual_studio()
    vcvars = install / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    if not vcvars.is_file():
        fail(f"{vcvars} not found")
    result = subprocess.run(f'"{vcvars}" >nul && set', shell=True, capture_output=True, text=True, check=False)
    if result.returncode != 0:
        fail(f"vcvars64.bat failed:\n{result.stdout}\n{result.stderr}")

    environment: dict[str, str] = {}
    for line in result.stdout.splitlines():
        key, separator, value = line.partition("=")
        if separator and key:
            environment[key] = value

    # Visual Studio ships Ninja with its CMake component.
    ninja_dir = install / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "Ninja"
    if not shutil.which("ninja", path=environment.get("PATH", "")) and (ninja_dir / "ninja.exe").is_file():
        environment["PATH"] = str(ninja_dir) + os.pathsep + environment.get("PATH", "")

    _msvc_environment = environment
    return environment


def build_environment() -> dict[str, str]:
    return msvc_environment() if platform.system() == "Windows" else dict(os.environ)


def build_directory(preset: str, asan: bool = False) -> Path:
    """build/<preset>, or build/<preset>-asan for the AddressSanitizer build of the same preset."""
    return ROOT / "build" / (f"{preset}-asan" if asan else preset)


def binary_directory(preset: str, config: str, asan: bool = False) -> Path:
    return build_directory(preset, asan) / "bin" / config


def run(command: list[str], environment: dict[str, str] | None = None, cwd: Path | None = None) -> int:
    print("> " + " ".join(f'"{part}"' if " " in part else part for part in command), flush=True)
    return subprocess.run(command, env=environment, cwd=cwd or ROOT, check=False).returncode


def require_cmake(environment: dict[str, str]) -> str:
    cmake = shutil.which("cmake", path=environment.get("PATH", ""))
    if not cmake:
        fail("cmake not found on PATH (CMake 3.28 or newer is required)")
    return cmake


def configure(preset: str, reconfigure: bool = False, extra: list[str] | None = None, asan: bool = False) -> None:
    """Configures the preset's build directory; with `asan` a separate build/<preset>-asan directory
    with MP_ENABLE_ASAN=ON (the same preset, so every platform gets one without extra presets)."""
    environment = build_environment()
    cmake = require_cmake(environment)
    directory = build_directory(preset, asan)
    if not reconfigure and (directory / "CMakeCache.txt").is_file():
        return
    command = [cmake, "--preset", preset]
    if asan:
        command += ["-B", str(directory), "-DMP_ENABLE_ASAN=ON"]
    if run([*command, *(extra or [])], environment) != 0:
        fail("CMake configuration failed")


def build(preset: str, config: str, targets: list[str] | None = None, jobs: int | None = None, verbose: bool = False, clean_first: bool = False, asan: bool = False) -> None:
    environment = build_environment()
    cmake = require_cmake(environment)
    if asan:
        # Build presets point at the preset's own directory: build the ASan directory by path.
        command = [cmake, "--build", str(build_directory(preset, True)), "--config", config]
    else:
        command = [cmake, "--build", "--preset", f"{preset}-{config.lower()}"]
    for target in targets or []:
        command += ["--target", target]
    if jobs:
        command += ["--parallel", str(jobs)]
    if clean_first:
        command.append("--clean-first")
    if verbose:
        command.append("--verbose")
    if run(command, environment) != 0:
        fail(f"{config} build failed")
