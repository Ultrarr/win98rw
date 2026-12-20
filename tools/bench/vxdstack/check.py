# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate one isolated V14 boot and the two unmodified code 11 paths."""
import argparse
from pathlib import Path
import re
import subprocess
import sys


def require(value, message):
    if not value:
        raise SystemExit("V14 FAIL " + message)


p = argparse.ArgumentParser()
p.add_argument("mode", choices=["control", "positive", "refusal"])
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
lines = [s for s in text.splitlines() if s.startswith(("V14 ", "DIOCTEST: V14 ", "S11 "))]
status = ["DIOCTEST: PASS", "dpmi: client exits with code 0", "ALL TESTS DONE"]
require([s for s in text.splitlines() if s.startswith(("dpmi: client exits", status[0], status[2]))]
        == status, "guest exit or completion")
require(lines and text.rindex(lines[-1]) < text.index(status[0]), "completion order")
if a.mode == "control":
    require("V14 " not in text, "diagnostic dispatch in control")
    subprocess.run(stack_check, check=True)
    sys.exit(0)
if a.mode == "refusal":
    require(lines[:2] == ["V14 refusal forced=1 entered=0 error=8 count=0",
                          "DIOCTEST: V14 refused without touching output"], "missing controlled refusal")
    lines = lines[2:]
require(len(lines) == 6 and all(s.startswith("S11 ") for s in lines[4:]), "missing, extra or reordered calls")
addr = r"([\da-fA-F]{8})"
for i, (error, count) in enumerate(((0, 6), (122, 0)), 1):
    pattern = (f"V14 call={i} base={addr} old={addr} back={addr} client={addr} "
               f"params={addr} countptr={addr} regs={addr} depth=([0-9]+)")
    row = re.fullmatch(pattern, lines[2*i - 2])
    require(row, f"bad call {i}")
    base, old, back, client, params, countptr, regs = [int(s, 16) for s in row.groups()[:-1]]
    depth = int(row.group(8))
    low, high = base + 64, base + 32768 - 64
    require(kernel_end <= base <= 0xc1400000 - 32768 and not base % 4096, "stack base")
    require(base >= top or base + 32768 <= top - 32768, "overlapping stacks")
    require(top - 32768 <= old == back <= top - 92 - 48 and not old % 4, "old ESP")
    require(client == top - 72 and 0 < depth < high - low, "client or pattern")
    slots = sorted(((params, 48), (countptr, 4), (regs, 28)))
    end = high - depth
    for pos, size in slots:
        require(pos % 4 == 0 and end <= pos <= high - 20 - size, "overlapping or out-of-range local")
        end = pos + size
    result = re.fullmatch(f"V14 return={i} error={error} count={count} phys=([0-9]+) free=([0-9]+)",
                          lines[2*i - 1])
    require(result and 8 <= int(result.group(2)) <= int(result.group(1)) <= 5120, "result or frame budget")
    print(f"call={i} error={error} count={count} changed_depth={depth} bytes")
subprocess.run(stack_check, check=True)
print("V14", a.mode, "PASS")
