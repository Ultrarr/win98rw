# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate VRTEST: posts before and during a wait, nested waits, unrelated IRQs."""
import argparse
import json
from pathlib import Path
import re

# One page less the header and the two sentinels.
STACK_ROOM = 4096 - 192 - 2 * 64
REPEATS = 64
NEST = "N1N2N3Dn3n2n1"

# What the driver and the client mark, in order. W and R are a caller's
# wait and return, P a post, H and E the interrupt or event that made it,
# N and n a nested wait and its return, D the deepest callback. A dot
# follows 120 ms in which no other call returned.
TRACE = {
    1: "P.W1R1.W2.PR2.",
    2: "W1PR1.W2.PR2.",
    3: "W1HPR1.W2.HPR2.",
    4: "W1EPR1.W2.PR2.",
    5: "W1HPR1.W2.HPR2.",
    6: "W1...W2.PR1..PR2.",
    # Who gets the one post when caller 2 brings it: at equal, higher and
    # lower priority than caller 1, by its own call, an interrupt, an event.
    7: "W1.W2PR2.PR1.",
    8: "W1.W2PR2.PR1.",
    9: "W1.W2PR2.PR1.",
    10: "W1.W2HPR2.PR1.",
    11: "W1.W2HPR2.PR1.",
    12: "W1.W2HPR1.PR2.",
    13: "W1.W2EPR2.PR1.",
    14: "W1.W2EPR2.PR1.",
    15: "W1.W2EPR1.PR2.",
    16: f"W1.{NEST}.N1N2N3DPn3n2n1R1.",
    17: f"W1.{NEST}W2.PR1.PR2.",
    18: "W1PR1W1HPR1W1EPR1W1HPR1" * (REPEATS // 4) + ".W2.HPR2.",
    # The lab kernel raises the interrupt inside the wait service.
    19: "W1HPR1.W2.PR2.",
    20: "W1HPR1.W2.PR2.",
    21: "W1.W2HPR1.PR2.",
    22: "W1.W2HPR1.PR2.",
    23: "W1.W2HPR2.PR1.",
    24: "W1.W2HPR1.PR2.",
}
# SE runs the higher priority caller before the controller leaves its own
# outermost wait. The lab finishes the controller's call first.
SE_TRACE = {16: f"W1.{NEST}.N1N2N3DPn3n2R1n1."}
ROUNDS = {"se": 18, "rw": 24}
STRAYS = {6: 36, 16: 2, 17: 1}
# Returns that used a token already there, without parking.
EARLY = {**dict.fromkeys((1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 13, 14), 1), 18: REPEATS}
NESTED = {17: 3}


def require(ok, why):
    if not ok:
        raise ValueError(why)


def check_round(number, body, mode):
    why = f"{mode} round {number}"
    trace = SE_TRACE.get(number, TRACE[number]) if mode == "se" else TRACE[number]
    calls = trace.count("R")
    row = dict(round=number, trace=trace)
    kernel = ""
    if mode == "rw":
        early = EARLY.get(number, 0)
        parked = calls - early
        peak = 2 if re.search(r"W1\.(?:N.*)?W2|W1\.\.\.W2", trace) else 1
        kernel = (rf"\nVRK peak={peak} parked={parked} early={early} posts={calls} held=0 "
                  rf"pages={calls},{calls} nested={NESTED.get(number, 0)} depth=([1-9][0-9]*)\n")
    tail = f" joins={calls} posts={calls} returns={calls} strays={STRAYS.get(number, 0)}\n"
    match = re.fullmatch(re.escape(trace) + kernel + re.escape(tail), body)
    require(match, f"{why} expected {trace[:60]}, found {body[:200]!r}")
    if mode == "rw":
        row.update(parked=parked, early=early, depth=int(match[1]))
        require(row["depth"] <= STACK_ROOM, why + " stack depth")
    return row


def check(text, mode):
    require(mode in ROUNDS, "invalid boot type")
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VR FAIL|RESULT: FAIL", text, re.I), mode + " guest failure")
    prefix, start, body = text.partition("VR r=1 ")
    require(start and not re.search(r"VR |VRK|dpmi: client exits|ALL TESTS DONE", prefix), mode + " start")
    end = "VR DONE\n"
    if mode == "rw":
        require(len(re.findall(r"vxdldr: RACEVXD  \(RACEVXD\) loaded, id 0\n", prefix)) == 1, "rw driver load")
        # The kernel reports each line that the driver takes and returns,
        # and the first four deliveries on each.
        body, seen = re.subn(r"vpicd: IRQ [34] from the hardware \([1-4]\), to [0-9a-f]+\n", "", body)
        require(seen == 8, "rw interrupts did not come from the hardware")
        body, lines = re.subn(r"vpicd: IRQ [34] (?:virtualized|physically (?:un)?masked|"
                              r"back to default behaviour)[^\n]*\n", "", body)
        require(lines == 8 * ROUNDS[mode], "rw interrupt lines were not all released")
        end = "vxdldr: RACEVXD  unloaded\n" + end + "dpmi: client exits with code 0\nALL TESTS DONE\n"
    require(body.endswith(end), mode + " unload, completion or exit")
    chunks = re.split(r"(?m)^VR r=(\d+) ", start + body[:-len(end)])[1:]
    require([int(n) for n in chunks[::2]] == list(range(1, ROUNDS[mode] + 1)),
            mode + " missing or duplicate rounds")
    return dict(mode=mode, rounds=[check_round(n, chunk, mode)
                                   for n, chunk in enumerate(chunks[1::2], 1)])


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=list(ROUNDS))
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log",
                        help="compare rounds 1-18 with a boot on Windows 98 SE")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode)
        if args.reference:
            require(args.mode == "rw", "only rw has a reference")
            ref = check(args.reference.read_bytes().decode("latin1"), "se")
            result["differs_from_se"] = [a["round"] for a, b in zip(result["rounds"], ref["rounds"])
                                         if a["trace"] != b["trace"]]
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VR FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
