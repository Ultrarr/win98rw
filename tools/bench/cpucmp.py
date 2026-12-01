#!/usr/bin/env python3
"""The CPU builds against the 486 build on the same profiles (docs/BUILD.md).

    cpucmp.py --out report.md 486/results.json pmmx/results.json p2/results.json

Each argument is a results.json of tools/bench/bench.py; the first one is
the reference (the 486 build, CPU=486), the others are compared with it on
every profile both measured. Under -icount every instruction takes the same
time, so a difference here is a difference in the number of instructions:
what the compiler's instruction choice (CMOV, FCOMI, ...) saves. The gain
from scheduling for the CPU's pipelines (-mtune) does not show in QEMU and
is measured on the real computers (docs/HARDWARE.md).
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bench import CPU_BUILDS, LABELS, METRICS, fmt  # noqa: E402

# what the compiler changes; memory and sizes are shown too, as they grow
# or shrink with the code
SHOWN = [m for m in METRICS if m[0] != "free_kb"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    ap.add_argument("--ref-label", help="name of the reference column (default: its build)")
    ap.add_argument("ref")
    ap.add_argument("others", nargs="+")
    a = ap.parse_args()
    ref = json.load(open(a.ref))
    rcpu = a.ref_label or CPU_BUILDS.get(ref.get("cpu") or "486", "486") + " build"
    lines = [f"## The CPU builds against the {rcpu}\n",
             "Same commit, same QEMU profiles with `-icount` (docs/BENCH.md): every "
             "instruction takes the same time, so the change is the change in the "
             "number of instructions. Scheduling for the CPU (`-mtune`) is not "
             "modelled by QEMU and only shows on real hardware.\n"]
    for path in a.others:
        if not os.path.exists(path):
            lines.append(f"`{path}`: missing.\n")
            continue
        res = json.load(open(path))
        cpu = CPU_BUILDS.get(res.get("cpu") or "?", res.get("cpu") or "?")
        for name, r in res.get("profiles", {}).items():
            rr = ref.get("profiles", {}).get(name)
            if not rr:
                continue
            lines.append(f"### {cpu} build on {name}\n")
            lines += [f"| Metric | {rcpu} | {cpu} build | change |", "|---|---:|---:|---:|"]
            for key, _label, unit, digits, *_ in SHOWN:
                new, old = r.get(key), rr.get(key)
                if new is None and old is None:
                    continue
                if new is None or old is None:
                    ch = "–"
                elif key == "idle_cpu_pct":
                    ch = f"{new - old:+.1f} pp"
                elif old:
                    ch = f"{(new - old) / old * 100:+.1f} %"
                else:
                    ch = "–"
                lines.append(f"| {LABELS[key]} | {fmt(old, digits)} {unit} | "
                             f"{fmt(new, digits)} {unit} | {ch} |")
            lines.append("")
    text = "\n".join(lines)
    if a.out:
        with open(a.out, "w") as f:
            f.write(text)
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
