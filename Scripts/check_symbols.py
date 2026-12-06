"""Fails when Melaphyre's static libraries define the same function or variable name twice.

One qualified name with two definitions breaks C++'s one-definition rule, and which definition a program
gets is up to the linker. MSVC puts return types into its symbol names and libstdc++ tags functions that
return std::string with [abi:cxx11], so Windows and Linux usually keep two such definitions apart and hide
the bug. libc++ (macOS) gives both one symbol: the linker silently keeps one and the other's callers read
the wrong type. The editor's Melaphyre::Base64 (whose Decode returned a std::string) shadowed the engine's
(returning bytes) that way, and the macOS unit tests hung in a corrupted vector.

The check compares demangled names with their ABI tags removed, across every object file of every
libMelaphyre*.a in the given directory. Only strong definitions count: inline functions and template
instantiations are weak, and the linker merges those by design. Needs nm (binutils or LLVM) on ELF
libraries, so it runs on Linux: macOS nm prints Mach-O weak definitions as T (every inline function
would count), and the Linux build compiles the same names.

    python3 Scripts/check_symbols.py build/linux-gcc/bin/Debug
"""

import argparse
import pathlib
import re
import shutil
import subprocess
import sys

ABI_TAG = re.compile(r"\[abi:[A-Za-z0-9_]+\]")
# Global definitions in text, data, bss and read-only data.
STRONG_TYPES = {"T", "D", "B", "R"}


def defined_names(nm: str, library: pathlib.Path) -> list[tuple[str, str]]:
    """(name without ABI tags, "library(object)") for every strong global definition."""
    command = [nm, "--defined-only", "--extern-only", "--demangle", str(library)]
    output = subprocess.run(command, check=True, capture_output=True, text=True).stdout
    location = library.name
    names = []
    for line in output.splitlines():
        if line.endswith(".o:") or line.endswith(".obj:"):
            location = f"{library.name}({line[:-1]})"
            continue
        parts = line.split(maxsplit=2)
        if len(parts) == 3 and parts[1] in STRONG_TYPES:
            names.append((ABI_TAG.sub("", parts[2]), location))
    return names


def main() -> int:
    parser = argparse.ArgumentParser(description="Fail when a name is defined twice in Melaphyre's libraries.")
    parser.add_argument("directory", type=pathlib.Path, help="the build's binary directory, for example build/linux-gcc/bin/Debug")
    args = parser.parse_args()

    nm = shutil.which("nm") or shutil.which("llvm-nm")
    if not nm:
        print("check_symbols: nm was not found", file=sys.stderr)
        return 2
    libraries = sorted(args.directory.glob("libMelaphyre*.a"))
    if not libraries:
        print(f"check_symbols: no libMelaphyre*.a in {args.directory}", file=sys.stderr)
        return 2

    locations: dict[str, set[str]] = {}
    for library in libraries:
        for name, location in defined_names(nm, library):
            locations.setdefault(name, set()).add(location)

    duplicates = {name: places for name, places in locations.items() if len(places) > 1}
    for name in sorted(duplicates):
        print(f"defined {len(duplicates[name])} times: {name}")
        for place in sorted(duplicates[name]):
            print(f"    {place}")
    print(f"check_symbols: {len(libraries)} libraries, {len(locations)} names, {len(duplicates)} defined more than once")
    return 1 if duplicates else 0


if __name__ == "__main__":
    sys.exit(main())
