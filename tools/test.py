"""Build the native C++ tests and replay tool, then run all offline checks."""

import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"


def run(*args):
    print("+", *args, flush=True)
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zig", action="store_true", help="use Python's ziglang package")
    parser.add_argument("--sanitize", action="store_true", help="enable ASan and UBSan")
    args = parser.parse_args()
    compiler = (
        [sys.executable, "-m", "ziglang", "c++"] if args.zig else [os.environ.get("CXX", "c++")]
    )
    flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-Itests/mock"]
    if args.sanitize:
        flags.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-g"])
    BUILD.mkdir(exist_ok=True)
    suffix = ".exe" if os.name == "nt" else ""
    for name, source in (
        ("protocol", "tests/protocol_test.cpp"),
        ("session", "tests/mock/session.cpp"),
        ("replay", "tools/replay.cpp"),
    ):
        run(*compiler, *flags, source, "-o", BUILD / (name + suffix))
    run(BUILD / ("protocol" + suffix))
    run(sys.executable, "-m", "unittest", "discover", "-s", "tests", "-v")


if __name__ == "__main__":
    main()
