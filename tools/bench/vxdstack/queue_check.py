# SPDX-License-Identifier: GPL-2.0-or-later
"""Check one QUEUEVXD boot and optionally compare its three orders to an SE boot."""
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
KERNEL = (r"\nVQK peak=3 parked=3 resumed=3 held=0 pages=24,24 "
          r"picks=([123]{3}) prio=([0-9]+,[0-9]+,[0-9]+)\n")


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def check_round(line, mode, number, enter, signal):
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
        picks, levels = match.group(4, 5)
        require(picks == order, why + " kernel selected different waiters")
        prio = [int(x) for x in levels.split(",")]
        require(prio == [LEVEL[signal[int(i) - 1]] for i in picks],
                why + " wrong live priorities")
        require(prio == sorted(prio, reverse=True), why + " higher priority bypassed")
        row.update(peak=3, parked=3, resumed=3, held=0, pages=[24, 24], picks=picks, prio=prio)
    return row


def check(text, mode):
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VQ FAIL", text, re.I), mode + " guest failure")
    # Ignore unrelated boot output but require one complete instance.
    markers = ("VQ ", "VQK", "vxdldr: QUEUEVXD", "dpmi: client exits", "ALL TESTS DONE")
    lines = [line for line in text.splitlines()
             if any(m in line for m in markers) or line.startswith(" joined=")]
    before = ["VQ VERSION=" + VERSION]
    after = ["VQ DONE"]
    width = 1
    if mode == "rw":
        before.append(LOAD)
        after = [UNLOAD, *after, "dpmi: client exits with code 0", "ALL TESTS DONE"]
        width = 3
    require(lines[:len(before)] == before and lines[-len(after):] == after,
            mode + " version, load, unload or exit")
    lines = lines[len(before):-len(after)]
    require(len(lines) == width * len(ROUNDS), mode + " missing or duplicate records")
    rows = []
    for i, (enter, signal) in enumerate(ROUNDS):
        line = "\n".join(lines[i * width:(i + 1) * width])
        require(line in text, f"{mode} interrupted round {i + 1}")
        rows.append(check_round(line, mode, i + 1, enter, signal))
    return dict(mode=mode, version=VERSION, orders=[r["returned"] for r in rows], rounds=rows)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["se", "rw"])
    parser.add_argument("log", type=Path)
    parser.add_argument("--reference", type=Path, metavar="SE.log")
    args = parser.parse_args(argv)
    try:
        result = check(args.log.read_bytes().decode("latin1"), args.mode)
        if args.reference:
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
