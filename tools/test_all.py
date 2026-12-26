"""Portable host regression tests. No Windows kernel or devices are accessed."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SUITES = (
    "MapperTests", "tests/MetricTests", "preflight/GeometryTests", "hid/TouchParserTests", "driver/ClockTests", "driver/ReportTests",
    "driver/tests/TestVhf", "driver/tests/EntryTests", "controller/ControllerTests",
    "controller/SwitchTests", "controller/PowerTests", "dryrun/LookupTests", "dryrun/StreamTests",
    "tests/WacomTests", "tests/WacomStreamTests", "tests/WacomMetricTests"
)


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "cl" if os.name == "nt" else "c++"))
    parser.add_argument("--sanitize", action="store_true", help="ASan and UBSan with Linux g++ or clang++")
    args = parser.parse_args()
    msvc = Path(args.cxx).stem.lower() in ("cl", "clang-cl")
    if args.sanitize and (msvc or os.name == "nt"):
        parser.error("--sanitize is for Linux host checks")
    run(sys.executable, "-B", "tools/profiles.py", "--check")
    run(sys.executable, "-B", "tools/test_profiles.py")
    run(sys.executable, "-B", "tools/test_candidate.py")
    with tempfile.TemporaryDirectory() as work:
        for unit in SUITES:
            source = ROOT / (unit + ".cpp")
            target = Path(work) / (source.stem + (".exe" if os.name == "nt" else ""))
            if msvc:
                flags = ["/nologo", "/W4", "/utf-8", "/EHsc", "/std:c++17",
                         "/Fe:" + str(target), "/Fo:" + str(target.with_suffix(".obj"))]
            else:
                flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-O1", "-o", str(target)]
            if args.sanitize:
                flags += ["-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
            run(args.cxx, *flags, str(source))
            run(str(target))
    options = ["--sanitize"] if args.sanitize else []
    run(sys.executable, "-B", "driver/tests/FilterTests.py", "--cxx", args.cxx, *options)


if __name__ == "__main__":
    main()
