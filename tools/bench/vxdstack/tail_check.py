# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate a VTTEST boot and compare its event order with Windows 98 SE."""
import argparse
import json
from pathlib import Path
import re

LOAD = (r"(?<=O)le: TAILVXD\.VXD: 1 objects, [0-9]+ fixups, DDB at (?P<base>[0-9a-f]{8})\n"
        r"le:   object 1 at (?P=base), [1-9][0-9]* bytes, flags 2047\n"
        r"vxdldr: TAILVXD  \(TAILVXD\) loaded, id 0\n(?=I)")
UNLOAD = r"(?<=U)vxdldr: TAILVXD  unloaded\n(?=K)"
NOTES = (r"kio: a (?:file call of a thread|page of a program) waits for the disk, the others run\n"
         r"|swap: [^\n]*\n")
COUNTERS = (r"\nVTK parked=(\d+) resumed=(\d+) early=(\d+) forced=(\d+) pages=(\d+),(\d+) depth=(\d+) "
            r"active=([01]) io=([01]) freed=(\d+) self=([01]) owners=(\d+) waiting=(\d+)\n")
FIELDS = "parked resumed early forced allocated released depth active io freed self owners waiting".split()

ONE = "OIYOW1G1!"
TWO = ONE + "YOW2G2!"
Z1, Z2 = "Z term=1 wait=258 code=77 ", "Z term=1 wait=258 code=78 "
END1 = "P0R1C final=0 code=77 LCUK"
SLOW = "OIYOW1G1[slow]!" + Z1
# What SE does, round by round. In round 5 either process may come first.
TRACES = {
    1: SLOW + " held=258 code=77 [fast]" + END1,
    2: SLOW + " held=258 code=77 [fast]" + END1,
    3: SLOW + " fresh=1 beat=0 held=258 code=77 [fast]" + END1,
    4: TWO + Z1 + Z2 + "P1R2C first=2 final=0 code=78  mid=258 code=77 " + END1,
    5: TWO + Z1 + Z2 + "P0R1C first=1 final=0 code=77  mid=258 code=78 P0R2C final=0 code=78 LCUK",
    6: TWO + "P0R2X2C final=0 code=42 " + Z1 + END1,
    7: ONE + Z1 + "LCKOT0R1C final=0 code=77 LCUK",
    8: ONE + "E wait=258 code=42  held=258 code=42 P0R1C final=0 code=42 LCUK",
    9: "YOIYOW2G2!!" + Z1 + "C final=0 code=5  orphan=258 code=77 OP0R2C final=0 code=77 LCUK",
    10: "OILCUKOT0YOW1R1X1G1C! final=0 code=42 LCK",
    11: TWO + Z1 + Z2 + "P0R2C final=0 code=78  late=258 code=77 ms=",
    12: "OYOW1G1!P0R1X1C final=0 code=42 YOW2G2!" + Z2 + "P0R2C final=0 code=78 LCK",
}


def call(**changes):
    """Counters of one process with a single forced call."""
    row = dict(parked=1, resumed=1, early=0, forced=1, allocated=1, released=1, active=0, io=0,
               freed=0, self=0, owners=0, waiting=0)
    return {**row, **changes}


PEER = dict(owners=1, waiting=1)
KERNEL = {
    1: [call(io=1)],
    2: [call(io=1, active=1)],
    3: [call()],
    4: [call(**PEER), call()],
    5: [call(**PEER), call()],
    6: [call(forced=0, **PEER), call()],
    7: [call()],
    8: [call(self=1)],
    9: [call()],
    10: [call(parked=0, resumed=0, early=1, forced=0)],
    11: [call(**PEER)],
    12: [call(forced=0), call()],
}


def require(ok, why):
    if not ok:
        raise ValueError(why)


def once(pattern, text, why, count=1):
    text, n = re.subn(pattern, "", text)
    require(n == count, why)
    return text


def check_round(text, mode, number):
    why = f"{mode} round {number}"
    row = dict(round=number)
    if mode == "rw":
        text = once(LOAD, text, why + " load", number != 12)
        text = once(UNLOAD, text, why + " unload", number < 10)
        children = 2 if number in (4, 5, 6, 9, 11, 12) else 1
        text = once(r'(?<=Y)CreateProcess: "C:\\VTTEST\.EXE" /VT[a-m][01] -> started\n', text,
                    why + " child launch", children)
        if number == 3:
            # In a small machine paging can end one request and start another
            # at this moment. Report which boots show the slot reused.
            text, count = re.subn(r"\nVTR reused=1 busy=1\n", "", text)
            require(count < 2, why + " thread slot reuse")
            row["reused_busy"] = bool(count)
        text = re.sub(NOTES, "", text)
        found = [dict(zip(FIELDS, map(int, m))) for m in re.findall(COUNTERS, text)]
        text = re.sub(COUNTERS, "", text)
        row["depth"] = max((c["depth"] for c in found), default=0)
        require(0 < row["depth"] < 4096 - 320, why + " stack depth")
        for c in found:
            del c["depth"]
            if number == 1:         # the timer may find it in the EXE first
                c["active"] = 0
            if number == 3:         # paging can finish just before the stop
                row["freed_waiting"] = c["freed"]
                require(c["freed"] or not row["reused_busy"], why + " reuse without a freed slot")
                require(c["freed"] < 2, why + " freed slots")
                c["freed"] = 0
        require(found == KERNEL[number], f"{why} counters {found}")
        row["calls"] = found
    trace = text.removeprefix(f"VT r={number} ").removesuffix("\n")
    expected = TRACES[number]
    if number == 11:
        match = re.fullmatch(re.escape(expected) + r"([1-9][0-9]{4})", trace)
        require(match, why + " trace " + trace)
        row["ms"] = int(match[1])
        require(31500 <= row["ms"] < 60000, why + " hold")
        trace = expected
    require(trace == expected, f"{why} trace {trace}")
    row["trace"] = trace
    return row


def check(text, mode, lost=False):
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VT FAIL|RESULT: FAIL|\?[0-9]", text, re.I), mode + " guest failure")
    numbers = [11] if lost else list(range(1, 11))
    if lost:
        tail = "VT HELD\n"
        if mode == "rw":
            numbers.append(12)
            middle = tail + r"dpmi: client exits with code 0\n\nVTE abandoned=1 pages=1\n(?:dpmi: [^\n]*\n)*"
            text = once(middle, text, "rw end of the first session")
            tail = "VT AGAIN DONE\n"
    else:
        tail = "VT DONE\n"
    if mode == "rw":
        tail += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    at = text.find(f"VT r={numbers[0]} ")
    require(at >= 0 and "VT" not in text[:at] and text.endswith(tail), mode + " start or completion")
    parts = re.split(r"(?m)(?=^VT r=)", text[at:len(text) - len(tail)])[1:]
    require(len(parts) == len(numbers), mode + " missing or extra rounds")
    return dict(mode=mode, rounds=[check_round(p, mode, n) for p, n in zip(parts, numbers)])


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["se", "rw"])
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log")
    parser.add_argument("--lost", action="store_true", help="the boot with a post that never comes")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode, args.lost)
        if args.reference:
            require(not args.reference.samefile(args.log), "reference must be a different boot")
            reference = check(args.reference.read_bytes().decode("latin1"), "se", args.lost)
            result["matches_se"] = all(a["trace"] == b["trace"]
                                       for a, b in zip(result["rounds"], reference["rounds"]))
            require(result["matches_se"], "event order differs from SE")
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VT FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
