# SPDX-License-Identifier: GPL-2.0-or-later
"""Extract WriteFile for check-kernel or run the host checks directly."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def macro_line(source, name):
    line, = (s for s in source.splitlines() if s.startswith("#define " + name + " "))
    return line + "\n"


def extract():
    """Keep the actual entry point, build guard, caller test and chunk loop."""
    path = Path("w32/kernel32/file.c")
    header = (ROOT / path.with_name("k32.h")).read_text(encoding="utf-8")
    for name in ["KIO", "WDM", "VXD", "XB_DATA", "SHARED_ARENA", "KIO_MAYWAIT", "K32_WAITS()"]:
        yield macro_line(header, name)
    source = (ROOT / path).read_text(encoding="utf-8")
    yield macro_line(source, "KIO_CHUNK")
    yield macro_line(source, "KIO_TURN_MS")
    for start, stop in [
        ("LOCALCALL DWORD dos_err(", "\n}\n"),
        ("static u32 io_watches;", "\n}\n"),
        ("static BOOL write_file(", "\n}\n"),
        ("__attribute__((noinline)) EXPORT BOOL WINAPI WriteFile(", "\n}\n"),
    ]:
        begin = source.index(start)
        end = source.index(stop, begin) + len(stop)
        line = source.count("\n", 0, begin) + 1
        yield f'#line {line} "{path.as_posix()}"\n'
        yield source[begin:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit", type=Path, metavar="PATH", help="only generate writeyield.inc")
    parser.add_argument("--cc", default=os.environ.get("HOSTCC", "gcc"))
    parser.add_argument("--expect-default", choices=("0", "1"), help="also build without -D")
    parser.add_argument("-D", choices=("K32_WRITE_PASS=0", "K32_WRITE_PASS=1"),
                        help="check only this explicit mode")
    args = parser.parse_args()
    if args.emit:
        args.emit.write_text("".join(extract()), encoding="utf-8")
        return
    modes = [args.D] if args.D else ["K32_WRITE_PASS=0", "K32_WRITE_PASS=1"]
    if args.expect_default is not None:
        modes.append("EXPECT_FINAL=" + args.expect_default)
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build, prefix="writeyield-") as tmp:
        run(Path(tmp), args.cc, modes)


def run(out, cc, modes):
    (out / "writeyield.inc").write_text("".join(extract()), encoding="utf-8")
    for mode in modes:
        label = mode[-1] if mode.startswith("K32") else "default"
        exe = out / ("writeyield-" + label + (".exe" if os.name == "nt" else ""))
        print(f"writeyield {mode}", flush=True)
        subprocess.run([cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-D" + mode, "-I", str(out), "tests/host/writeyield.c", "-o", str(exe)],
                       cwd=ROOT, check=True)
        subprocess.run([str(exe)], cwd=out, check=True, timeout=10)


if __name__ == "__main__":
    main()
