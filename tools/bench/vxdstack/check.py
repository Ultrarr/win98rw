# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate one isolated V14 boot and both code 11 waits."""
import argparse
from pathlib import Path
import re
import subprocess
import sys


def require(value, message):
    if not value:
        raise SystemExit("V14 FAIL " + message)


p = argparse.ArgumentParser()
p.add_argument("mode", choices=["control", "positive", "refusal", "pressure", "irq", "nested", "stress", "warm", "wait"])
p.add_argument("map", type=Path)
p.add_argument("log", type=Path)
a = p.parse_args()
root = Path(__file__).resolve().parents[3]
text = a.log.read_bytes().decode("latin1").replace("\r", "")
mapping = a.map.read_text(encoding="latin1").replace("\\", "/")
stack_check = [sys.executable, "-B", root / "tools/bench/stack.py", a.map, a.log]


def symbol(name):
    addresses = re.findall(r"(?m)^[ \t]*(0x[\da-fA-F]+)[ \t]+" + name + r"\b", mapping)
    require(len(addresses) == 1, "missing or ambiguous " + name)
    return int(addresses[0], 16)


top = symbol("boot_stack_top")
kernel_end = symbol("_kernel_end")
require(("v14_handoff" in mapping) == (a.mode != "control"), "wrong kernel variant")
if a.mode != "control":
    require(re.search(r"(?m)^LOAD .*/" + a.mode + r"/kernel/dioc\.o$", mapping), "wrong mode in map")
require(0xc0008000 <= top < 2**32 and not top % 16, "invalid boot stack")
require(not re.search("panic:|watchdog:|V14 invariant|DIOCTEST: FAIL", text, re.I), "guest failure")
lines = [s for s in text.splitlines() if s.startswith(("V14", "DIOCTEST: V14", "S11 "))]
status = ["DIOCTEST: PASS", "dpmi: client exits with code 0", "ALL TESTS DONE"]
require([s for s in text.splitlines() if s.startswith(("dpmi: client exits", status[0], status[2]))]
        == status, "guest exit or completion")
require(lines and text.rindex(lines[-1]) < text.index(status[0]), "completion order")
if a.mode == "control":
    require("V14" not in text, "diagnostic dispatch in control")
    subprocess.run(stack_check, check=True)
    sys.exit(0)
combined = a.mode in ("stress", "warm")
pressure = combined or a.mode == "pressure"
irq = combined or a.mode == "irq"
nested = combined or a.mode == "nested"
addr = r"([\da-fA-F]{8})"


def event(pattern, name):
    m = re.fullmatch(pattern, lines.pop(0)) if lines else None
    require(m, "missing or malformed " + name)
    return m


def validate_slots(base, depth, params, countptr, regs):
    low, high = base + 64, base + 32768 - 64
    require(kernel_end <= base <= 0xc1400000 - 32768 and not base % 4096, "stack base")
    require(base >= top or base + 32768 <= top - 32768, "overlapping stacks")
    require(0 < depth < high - low, "pattern")
    end = high - depth
    for pos, size in sorted(((params, 48), (countptr, 4), (regs, 28))):
        require(pos % 4 == 0 and end <= pos <= high - 20 - size, "overlapping or out-of-range local")
        end = pos + size


require(("v14_irq_cli" in mapping) == irq, "wrong IRQ variant")
require(("v14_nested_service" in mapping) == nested, "wrong nested variant")
if pressure:
    m = event(r"V14 pressure held=(\d+) largest=(\d+) free=(\d+) phys=(\d+) restored=(\d+),(\d+)", "fragmentation")
    held, largest, free0, phys0, free1, phys1 = map(int, m.groups())
    require((free0, phys0) == (free1, phys1), "memory after refusal")
    require(0 < held <= 640 and largest < 8 and held + 64 <= free0 <= phys0 <= 5120, "frame pressure")
    # Every eighth frame is occupied. Each gap between free runs needs
    # an occupied frame, so N occupied frames allow at most N + 1 runs.
    left = phys0 - held
    require(left <= 640 * 7 and left <= largest * (5120 - left + 1), "impossible free runs")
if pressure or a.mode == "refusal":
    require(lines[:2] == [f"V14 refusal forced={int(not pressure)} entered=0 error=8 count=0",
                          "DIOCTEST: V14 refused without touching output"], "missing refusal")
    lines = lines[2:]
if irq:
    irq_row = event(f"V14 irq=0 frame={addr} sp={addr} resume={addr} hits=([0-9]+)", "timer")
    frame, sp, resume = (int(x, 16) for x in irq_row.groups()[:3])
    # The guest counts completed IRQ 0 handlers in an unsigned dword.
    require(0 < int(irq_row[4]) <= 0xffffffff, "IRQ count")
    require(not frame % 4 and frame + 68 == sp and resume == symbol("v14_irq_cli"), "IRQ return")
if nested:
    nested_rows, lines = lines[:2], lines[2:]
if a.mode == "warm":
    require(len(lines) == 7 and lines.pop(4) ==
            "DIOCTEST: V14 x87 calls=3 values=2 rounding=down restored=1", "x87 state")
wait = a.mode == "wait"
if wait:
    sys.path.insert(0, str(root / "tools/bench"))
    from stack import check as check_wait
    done = "DIOCTEST: two VMM time-outs signalled two waits: PASS"
    require(len(lines) == 6 and text.splitlines().count(done) == 1 and
            text.rindex(lines[-1]) < text.index(done) < text.index(status[0]), "wait completion")
    # Driver prints before the matching kernel return, once per call.
    samples = lines[::3]
    lines = [s for i, s in enumerate(lines) if i % 3]
else:
    require(len(lines) == 6 and all(s.startswith("S11 ") for s in lines[4:]), "missing, extra or reordered calls")
results = ((0, 4), (0, 4)) if wait else ((0, 6), (122, 0))
for i, (error, count) in enumerate(results, 1):
    pattern = (f"V14 call={i} base={addr} old={addr} back={addr} client={addr} "
               f"params={addr} countptr={addr} regs={addr} depth=([0-9]+)")
    row = re.fullmatch(pattern, lines[2*i - 2])
    require(row, f"bad call {i}")
    base, old, back, client, params, countptr, regs = [int(s, 16) for s in row.groups()[:-1]]
    depth = int(row.group(8))
    low, high = base + 64, base + 32768 - 64
    require(top - 32768 <= old == back <= top - 92 - 48 and not old % 4, "old ESP")
    require(client == top - 72, "client")
    validate_slots(base, depth, params, countptr, regs)
    result = re.fullmatch(f"V14 return={i} error={error} count={count} phys=([0-9]+) free=([0-9]+)",
                          lines[2*i - 1])
    require(result and 8 <= int(result.group(2)) <= int(result.group(1)) <= 5120, "result or frame budget")
    phys, free = map(int, result.groups())
    if wait:
        check_wait(top, samples[i - 1], i, separate=(high - depth, high, params, countptr, regs))
    if i == 1:
        if irq:
            require(high - depth <= frame < sp < min(params, countptr, regs), "IRQ frame position")
        if nested:
            from nested import check
            check(nested_rows, base, client, phys, free, high - depth,
                  min(params, countptr, regs), validate_slots, require)
    print(f"call={i} error={error} count={count} changed_depth={depth} bytes")
if not wait:
    subprocess.run(stack_check, check=True)
print("V14", a.mode, "PASS")
