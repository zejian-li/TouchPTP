"""Compile and run the live filter callbacks in an isolated host process.

python driver/tests/FilterTests.py --cxx cl
python3 driver/tests/FilterTests.py --cxx g++ --sanitize

Python 3 and a C++17 host compiler are required. No kernel module or device is opened.
All generated files go in a temporary directory, removed after the process exits.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def section(path, start, end):
    source = path.read_text(encoding="utf-8-sig")
    if (start and source.count(start) != 1) or source.count(end) != 1:
        raise ValueError(f"{path.name} changed, review host test boundaries")
    first = source.index(start)
    last = source.index(end, first)
    line = source.count("\n", 0, first) + 1
    return f'#line {line} "{path.as_posix()}"\n' + source[first:last] + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "cl" if os.name == "nt" else "c++"))
    parser.add_argument("--sanitize", action="store_true", help="Enable ASan and UBSan on GCC/Clang")
    parser.add_argument("--work-dir", help="Parent directory for temporary output")
    args = parser.parse_args()
    msvc = Path(args.cxx).stem.lower() in ("cl", "clang-cl")
    if msvc and args.sanitize:
        parser.error("--sanitize requires g++ or clang++")
    source = HERE.parent / "TouchFilter.cpp"
    with tempfile.TemporaryDirectory(dir=args.work_dir) as tmp:
        build = Path(tmp).resolve()
        (build / "FilterVhf.inc").write_text(
            section(HERE / "TestVhf.cpp", "", '#include "../TouchVhf.cpp"'), encoding="utf-8")
        (build / "FilterCode.inc").write_text(
            section(source, "struct FILTER {", "static NTSTATUS makeController(")
            + section(source, "static const TP_PROFILE* bindingFor(", "NTSTATUS TpAdd("), encoding="utf-8")
        for name in ("FilterTests", "WacomFilterTests"):
            executable = build / (name + (".exe" if os.name == "nt" else ""))
            cpp = str(HERE / (name + ".cpp"))
            if msvc:
                cmd = [args.cxx, "/nologo", "/EHsc", "/std:c++17", "/W4", "/utf-8",
                       f"/I{build}", f"/I{HERE}", cpp, f"/Fe:{executable}"]
            else:
                cmd = [args.cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-multichar",
                       "-I", str(build), "-I", str(HERE), cpp, "-o", str(executable)]
                if args.sanitize:
                    cmd.extend(["-fno-pie","-no-pie","-g", "-O1", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"])
            subprocess.run(cmd, check=True, cwd=build)
            subprocess.run([str(executable)], check=True, cwd=build)


if __name__ == "__main__":
    main()
