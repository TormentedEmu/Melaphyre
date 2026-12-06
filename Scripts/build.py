#!/usr/bin/env python3
"""Configure and build Melaphyre with the CMake preset for this host.

    python Scripts/build.py                     # Debug
    python Scripts/build.py --config Release
    python Scripts/build.py --target Melaphyre-Tests --config Dist
    python Scripts/build.py --reconfigure       # re-run CMake configuration first
    python Scripts/build.py --asan              # AddressSanitizer build in build/<preset>-asan
    python Scripts/build.py --keep-going        # report every compile error, not only the first

On Windows the Visual Studio developer environment (cl, link, Ninja) is imported automatically,
so the script works from any shell.
"""

from __future__ import annotations

import argparse
import shutil
import sys

import mpbuild


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--config", default="Debug", choices=mpbuild.CONFIGS, help="build configuration (default: Debug)")
    parser.add_argument("--preset", default=None, help="CMake configure preset (default: the one for this host)")
    parser.add_argument("--target", action="append", default=[], help="build only this target (repeatable)")
    parser.add_argument("--reconfigure", action="store_true", help="re-run the CMake configuration step")
    parser.add_argument("--clean", action="store_true", help="delete the build directory first")
    parser.add_argument("--jobs", type=int, default=None, help="parallel build jobs")
    parser.add_argument("--verbose", action="store_true", help="print every compiler command")
    parser.add_argument("--keep-going", action="store_true", help="after an error, go on building whatever does not depend on it (every error in one run)")
    parser.add_argument("--cmake-arg", action="append", default=[], help="extra -D argument for configuration (repeatable)")
    parser.add_argument("--asan", action="store_true", help="AddressSanitizer build (MP_ENABLE_ASAN) in build/<preset>-asan")
    args = parser.parse_args()

    preset = args.preset or mpbuild.host_preset()
    directory = mpbuild.build_directory(preset, args.asan)
    if args.clean and directory.exists():
        print(f"Removing {directory}")
        shutil.rmtree(directory)

    mpbuild.configure(preset, reconfigure=args.reconfigure or bool(args.cmake_arg), extra=args.cmake_arg, asan=args.asan)
    mpbuild.build(preset, args.config, args.target, args.jobs, args.verbose, asan=args.asan, keep_going=args.keep_going)
    print(f"\nBuild succeeded: {mpbuild.binary_directory(preset, args.config, args.asan)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
