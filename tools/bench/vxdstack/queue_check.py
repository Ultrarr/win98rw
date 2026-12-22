# SPDX-License-Identifier: GPL-2.0-or-later
"""Check a QUEUEVXD or SCALEVXD boot, optionally comparing QUEUEVXD to SE."""
import argparse
import json
from pathlib import Path
import re


ROUNDS = (("NNN", "NNN"), ("LHN", "LHN"), ("LHN", "NLH"))
LEVEL = {"L": 6, "N": 8, "H": 10}
# GetVersion is identical on both images. The SE reference depends on
# boot provenance. Only the lab contributes kernel records and DOS exit.
VERSION = "C0000A04"
LOAD = "vxdldr: QUEUEVXD (QUEUEVXD) loaded, id 0"
UNLOAD = "vxdldr: QUEUEVXD unloaded"
STACK_PAGES = (1, 2, 8)
PAGES = r"pages=(?P<allocated>[0-9]+),(?P<freed>[0-9]+)"
DEPTH = r" depth=(?P<depth>[0-9]+)"
KERNEL = (rf"\nVQK peak=3 parked=3 resumed=3 held=0 {PAGES} "
          r"picks=(?P<picks>[123]{3}) prio=(?P<prio>[0-9]+,[0-9]+,[0-9]+)"
          rf"(?:{DEPTH})?\n")
EXIT = ["dpmi: client exits with code 0", "ALL TESTS DONE"]


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def stack_stats(match, count, pages_per_stack, why):
    allocated, freed = map(int, match.group("allocated", "freed"))
    pages, remainder = divmod(allocated, count)
    require(allocated == freed and not remainder and pages in STACK_PAGES,
            why + " invalid page counts")
    stats = dict(pages=[allocated, freed])
    if match["depth"] is None:
        # The original 32 KiB queue probe did not measure stack depth.
        require(pages == 8 and pages_per_stack is None, why + " missing stack depth")
    else:
        require(pages_per_stack is None or pages == pages_per_stack, why + " wrong stack size")
        stats["depth"] = int(match["depth"])
        require(0 < stats["depth"] <= 4096 * pages - 320, why + " stack depth outside usable range")
    return stats


def check_round(line, mode, number, enter, signal, pages_per_stack):
    # Cleanup (5) inserts one kernel line between the last driver's
    # return and the client's report. Never merge lines across rounds.
    kernel = KERNEL if mode == "rw" else ""
    match = re.fullmatch(
        rf"VQ r={number} enter={enter} signal={signal} W1G1W2G2W3G3"
        rf"PR([123])PR([123])PR([123]){kernel}"
        r" joined=123 returned=([123]{3}) gates=3 signals=3 returns=3 timeouts=0", line)
    why = f"{mode} round {number}"
    require(match, why + " incomplete trace, bad counters or fallback")
    order = "".join(match.groups()[:3])
    require(sorted(order) == list("123") and order == match.groups()[-1],
            why + " driver marks disagree with returned waiter IDs")
    row = dict(round=number, enter=enter, signal=signal, returned=order)
    if mode == "rw":
        picks, levels = match.group("picks", "prio")
        require(picks == order, why + " kernel selected different waiters")
        prio = [int(x) for x in levels.split(",")]
        require(prio == [LEVEL[signal[int(i) - 1]] for i in picks],
                why + " wrong live priorities")
        require(prio == sorted(prio, reverse=True), why + " higher priority bypassed")
        row.update(peak=3, parked=3, resumed=3, held=0,
                   **stack_stats(match, 3, pages_per_stack, why), picks=picks, prio=prio)
    return row


def check_scale(text, lines, pages_per_stack):
    require(pages_per_stack is not None, "scale requires --pages-per-stack")
    require(len(lines) == 9 and lines[0] == "vxdldr: SCALEVXD (SCALEVXD) loaded, id 0" and
            lines[-4:] == ["vxdldr: SCALEVXD unloaded", "VQS DONE", *EXIT],
            "scale load, record count, unload or exit")
    rows = []
    for number, rejected in ((1, 1), (2, 0)):
        why = f"scale round {number}"
        pair = "\n".join(lines[2 * number - 1:2 * number + 1])
        require(pair in text, why + " interrupted records")
        match = re.fullmatch(
            rf"VQK peak=40 parked=40 resumed=40 held=0 {PAGES} rejected={rejected}{DEPTH}\n"
            rf"VQS r={number} joined=40 gates=40 rejected={rejected} posts=40 returns=40 "
            r"order=(?P<order>[1-9][0-9]?(?:,[1-9][0-9]?){39})", pair)
        require(match, why + " bad counts, rejection or order")
        order = [int(x) for x in match["order"].split(",")]
        expected = list(range(1, 41))
        if number == 2:
            # IDs repeat low, normal, high. Keep FIFO within each priority.
            expected = [i for first in (3, 2, 1) for i in range(first, 41, 3)]
        require(order == expected, why + " wrong wake order")
        rows.append(dict(round=number, peak=40, parked=40, resumed=40, held=0,
                         **stack_stats(match, 40, pages_per_stack, why), joined=40, gates=40,
                         rejected=rejected, posts=40, returns=40, order=order))
    return dict(mode="scale", rounds=rows)


def check(text, mode, pages_per_stack=None):
    require(pages_per_stack is None or (mode in ("rw", "scale") and pages_per_stack in STACK_PAGES),
            "invalid pages per stack for " + mode)
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VQS? FAIL", text, re.I), mode + " guest failure")
    # Ignore unrelated boot output but require one complete instance.
    markers = ("VQ ", "VQK", "VQS ", "vxdldr: QUEUEVXD", "vxdldr: SCALEVXD",
               "dpmi: client exits", "ALL TESTS DONE")
    lines = [line for line in text.splitlines()
             if any(m in line for m in markers) or line.startswith(" joined=")]
    if mode == "scale":
        return check_scale(text, lines, pages_per_stack)
    before = ["VQ VERSION=" + VERSION]
    after = ["VQ DONE"]
    width = 1
    if mode == "rw":
        before.append(LOAD)
        after = [UNLOAD, *after, *EXIT]
        width = 3
    require(lines[:len(before)] == before and lines[-len(after):] == after,
            mode + " version, load, unload or exit")
    lines = lines[len(before):-len(after)]
    require(len(lines) == width * len(ROUNDS), mode + " missing or duplicate records")
    rows = []
    for i, (enter, signal) in enumerate(ROUNDS):
        line = "\n".join(lines[i * width:(i + 1) * width])
        require(line in text, f"{mode} interrupted round {i + 1}")
        rows.append(check_round(line, mode, i + 1, enter, signal, pages_per_stack))
    if mode == "rw":
        require(len({(row["pages"][0], "depth" in row) for row in rows}) == 1,
                "mixed stack sizes or missing depth across rounds")
    return dict(mode=mode, version=VERSION, orders=[r["returned"] for r in rows], rounds=rows)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["se", "rw", "scale"])
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log")
    parser.add_argument("--pages-per-stack", type=int, choices=STACK_PAGES,
                        help="require this stack size and a depth measurement on every round")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode, args.pages_per_stack)
        if args.reference:
            require(args.mode != "scale", "scale has no SE reference")
            require(not args.reference.samefile(args.log), "reference must be a different boot")
            ref = check(args.reference.read_bytes().decode("latin1"), "se")
            require(result["orders"] == ref["orders"],
                    f"return orders {result['orders']} differ from SE {ref['orders']}")
            result["reference"] = dict(version=ref["version"], orders=ref["orders"], match=True)
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VQ FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
