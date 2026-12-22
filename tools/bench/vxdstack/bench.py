# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate the separate cost build, or check one control/cost log and emit JSON."""
import argparse
import json
from pathlib import Path
import re
from statistics import median

src = Path(__file__).resolve().parent
root = src.parents[2]


def splice(text, before, after):
    if text.count(before) != 1:
        raise SystemExit("source changed near " + repr(before))
    return text.replace(before, after)


def generate(name):
    lab = root / "build/vxdstack" / name / "src"
    lab.mkdir(parents=True, exist_ok=True)
    kernel = (root / "kernel/dioc.c").read_text(encoding="utf-8")
    anchor = "static struct dioc *slot(void)"
    kernel = splice(kernel, anchor, '#include "cost.inc"\n\n' + anchor)
    kernel = splice(kernel, "        d->hwin32 = a[5];\n        u32 got = 0;",
                    """        d->hwin32 = a[5];
        if (v14_cost(d, r, a, in, out, &e))
            break;
        u32 got = 0;""")
    asm = (root / "kernel/vxdcall.asm").read_text(encoding="utf-8")
    asm += "\n" + (src / "handoff.asm").read_text(encoding="utf-8")
    guest = (root / "tests/dioctest.c").read_text(encoding="utf-8")
    anchor = "void __stdcall start(void)"
    guest = splice(guest, anchor, '#include "guest.inc"\n\n' + anchor)
    anchor = '    n = 0;\n    CHECK(DeviceIoControl(a, 1, "abcdef", 6, buf, sizeof buf, &n, NULL)'
    guest = splice(guest, anchor, '    CHECK(v14_bench(a), "V14 timing or output");\n' + anchor)
    for name, body in (("dioc.c", kernel), ("vxdcall.asm", asm), ("guest.c", guest)):
        path = lab / name
        if path.exists():
            if path.read_text(encoding="utf-8") != body:
                raise SystemExit(f"stale copy: {path}")
        else:
            with path.open("x", encoding="utf-8", newline="\n") as f:
                f.write(body)


def require(ok, message):
    if not ok:
        raise SystemExit("V14 cost FAIL " + message)


def check(mode, path):
    text = path.read_bytes().decode("latin1")
    policy = mode.startswith("policy")
    slots, rounds = ("ABCDEFG", 7) if policy else ("ABC", 9)
    warm, calls = len(slots), len(slots) * rounds * 128
    require(not re.search(r"panic:|watchdog:|DIOCTEST: FAIL|^S11 ", text, re.I | re.M),
            "guest failure or stack tracing")
    lines = [s for s in text.splitlines() if s.startswith(
        ("V14 ", "DIOCTEST: V14 ", "DIOCTEST: PASS", "dpmi: client exits", "ALL TESTS DONE"))]
    dispatch = []
    result = {}
    if not mode.endswith("control"):
        each = 1 + rounds * 128
        totals = " ".join(f"{k}={each}" for k in slots)
        require(lines[:1] == [f"V14 cost {totals} balanced={warm + calls}"], "dispatch totals")
        dispatch = [each] * len(slots)
        lines = lines[1:]
    if mode == "policy":
        match = re.fullmatch(r"V14 policy idle=1 scan=(\d+),(\d+) top=(\d+) free=(\d+)", lines[0])
        require(match, "kept stack")
        scan1, scan8, top, free = map(int, match.groups())
        require(0 < scan1 <= top and 8 <= scan8 <= top and free < top, "frame search")
        result = dict(kept_pages_idle=1, frames_searched=dict(one=scan1, eight=scan8),
                      top_frame=top, free_frames=free)
        lines = lines[1:]
    require(len(lines) == rounds + 4 and
            lines[0] == f"DIOCTEST: V14 QPC=1193182 block=128 warm={warm} calls={calls}",
            "header or unexpected records")
    require(lines[-3:] == ["DIOCTEST: PASS", "dpmi: client exits with code 0", "ALL TESTS DONE"],
            "completion")
    ticks = {k: [] for k in slots}
    fields = " ".join(rf"{k}=(\d+)" for k in slots)
    for i, row in enumerate(lines[1:rounds + 1], 1):
        match = re.fullmatch(rf"DIOCTEST: V14 round={i} {fields}", row)
        require(match, f"round {i}")
        for key, n in zip(ticks, map(int, match.groups())):
            require(0 < n <= 0xffffffff, f"QPC delta {key}{i}")
            ticks[key].append(n)

    # The unchanged kernel runs the same direct path for all slots.
    def us(n):
        return round(n * 1_000_000 / (1193182 * 128), 5)

    pairs = {}
    for x, y in ("BA", "CB", "DA", "BD", "ED", "FB", "GF") if policy else ("BA", "CB", "CA"):
        delta = [a - b for a, b in zip(ticks[x], ticks[y])]
        pairs[x + "-" + y] = dict(median_us=us(median(delta)), ticks=delta,
                                   positive=sum(d > 0 for d in delta), equal=delta.count(0))
    print(json.dumps(dict(mode=mode, qpc_hz=1193182, calls_per_block=128, warm_calls=warm,
                          dispatches=dispatch, ticks=ticks, paired_rounds=rounds,
                          median_us={k: us(median(v)) for k, v in ticks.items()},
                          differences=pairs, **result), indent=2))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("mode", nargs="?", choices=["control", "cost", "policy-control", "policy"])
    p.add_argument("log", nargs="?", type=Path)
    p.add_argument("--generate", choices=["cost", "policy"], default="cost")
    args = p.parse_args()
    if args.mode and args.log:
        check(args.mode, args.log)
    elif args.mode or args.log:
        p.error("supply both mode and log, or neither to generate the sources")
    else:
        generate(args.generate)
