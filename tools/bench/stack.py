#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check one synchronous DIOCTEST boot against its own kernel link map."""
import argparse
from pathlib import Path
import re

BOOT_STACK_SIZE = 32768  # kernel/entry.asm


def require(ok, message):
    if not ok:
        raise SystemExit("stackobs failed: " + message)


def check(top, line, index, *, separate=None):
    require(re.fullmatch(r"S11(?: [0-9A-F]{8}){15}", line), f"malformed row {index}")
    (signals, enter, wait, event, signal, signalled, woke, leave,
     params, count, client, params_out, count_out, client_out,
     event_client) = (int(word, 16) for word in line.split()[1:])
    require(signals == index, f"call {index} returned {signals} signals")
    samples = [enter, wait, event, signal, signalled, woke, leave]
    client_top = top
    low = top - BOOT_STACK_SIZE
    if separate is not None:
        # The kernel records these addresses independently of the driver's
        # samples. The client trap still belongs to the original boot stack.
        low, top, expected_params, expected_count, regs = separate
        require((params, count) == (expected_params, expected_count) and enter < regs,
                f"call {index} driver and kernel disagree on stack locals")
    require(all(low <= sp < top and sp % 4 == 0 for sp in samples),
            f"call {index} outside stack or misaligned")
    require(enter == leave and wait == woke and signal == signalled,
            f"call {index} did not restore ESP")
    require(enter - wait == 16 and event - signal == 32 and wait > event,
            f"call {index} unexpected nesting or push count")
    require((params, count, client) == (params_out, count_out, client_out),
            f"call {index} changed DIOCParams, count or client pointer")
    require(event_client == client, f"call {index} changed event client")
    # This synchronous ring-3 call uses the initial ESP0 (v86_enter_dos).
    # The 14 DWORDs from edi through ss end at ESP0, below 16 bytes
    # reserved for V86. The five DWORDs before edi hold gs through vec.
    require(client == client_top - 16 - 14 * 4, f"call {index} client frame does not match kernel.map")
    frame = client - 5 * 4 if separate is None else top
    for name, ptr, size in (("DIOCParams", params, 48), ("count", count, 4)):
        require(ptr % 4 == 0 and enter < ptr <= frame - size,
                f"call {index} unexpected {name} address")
    require(count + 4 <= params or params + 48 <= count,
            f"call {index} count overlaps DIOCParams")
    print(f"call={index} enter={top-enter} wait={top-wait} event={top-event} "
          f"signal={top-signal} sampled_max={top-min(samples)} "
          f"extra_from_enter={enter-min(samples)} bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("map", type=Path)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    symbols = re.findall(rb"(?m)^[ \t]*(0x[0-9a-fA-F]+)[ \t]+boot_stack_top[ \t]*\r?$",
                         args.map.read_bytes())
    require(len(symbols) == 1, "expected one boot_stack_top in the matching kernel.map")
    top = int(symbols[0], 16)
    require(0xc0000000 + BOOT_STACK_SIZE <= top <= 0xffffffff and top % 16 == 0,
            "invalid boot_stack_top")
    log = args.log.read_bytes().decode("latin1")
    require("ALL TESTS DONE" in log and not re.search(r"panic:|watchdog:", log, re.I),
            "incomplete boot, panic or watchdog")
    rows = [line for line in log.splitlines() if line.startswith("S11 ")]
    require(len(rows) == 2, f"expected two rows, got {len(rows)}")
    print(f"boot_stack_top=0x{top:08x}")
    for i, row in enumerate(rows, 1):
        check(top, row, i)
    require("DIOCTEST: two VMM time-outs signalled two waits: PASS" in log
            and "DIOCTEST: PASS" in log and "DIOCTEST: FAIL" not in log,
            "the original test did not pass")


if __name__ == "__main__":
    main()
