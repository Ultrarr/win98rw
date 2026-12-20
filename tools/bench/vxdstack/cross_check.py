# SPDX-License-Identifier: GPL-2.0-or-later
"""Check VXTEST's independent opens and external TerminateProcess against SE."""
import argparse
import json
from pathlib import Path
import re


LOAD = (r"le: LIFEVXD\.VXD: 1 objects, [0-9]+ fixups, DDB at (?P<base>[0-9a-f]{8})\n"
        r"le:   object 1 at (?P=base), [1-9][0-9]* bytes, flags 2047\n"
        r"vxdldr: LIFEVXD  \(LIFEVXD\) loaded, id 0\n")
UNLOAD = r"vxdldr: LIFEVXD  unloaded\n"
CHILD = r'CreateProcess: "C:\\VXTEST\.EXE" /VXCHILD -> started\n'


def require(ok, why):
    if not ok:
        raise ValueError(why)


def check_round(line, mode, number):
    why = f"{mode} round {number}"
    child = number == 2
    row = dict(round=number, init=True, session=1)
    if child:
        # The exit code is visible before the process object is signalled.
        # The timer must still return the driver wait, without a user X.
        head = "POI1DWGS!Z term=1 wait=258 code=77TR"
        tail = "CU final=0 code=77"
        row.update(term=1, wait=258, code=77, final=0, final_code=77)
    else:
        # Round 3 waits on the second handle. The third runs the nested
        # call and signals, then the second closes before the last one.
        extra_open, extra_close = ("Hh", "LCK") if number == 3 else ("", "")
        head = f"OIQq{extra_open}1DWGLCK[NVvn]BARXMJF{extra_close}L"
        tail = "CUK exit=1"
        row["exit"] = 1
    row["trace"] = head + tail
    before, after = re.escape(head), re.escape(tail)
    counters = ""
    if mode == "rw":
        before = before.replace("OI", "O" + LOAD + "I")
        if child:
            before = before.replace("PO", "P" + CHILD + "O")
        after = after.replace("CU", "CU" + UNLOAD)
        aliases = {1: 1, 2: 0, 3: 2}[number]
        nested, external = int(not child), int(child)
        pages = 1 if child else 4
        counters = (rf"\nVXK aliases={aliases} nested={nested} external={external}\n"
                    rf"VLK irq=0 immediate={nested} process={external} close=0 "
                    rf"pages={pages},{pages} depth=(?P<depth>[1-9][0-9]{{0,3}})\n")
        row.update(aliases=aliases, nested=nested, external=external, irq=0, immediate=nested,
                   process=external, close=0, pages=[pages, pages])
    match = re.fullmatch(rf"VX r={number} {before}{counters}{after}\n", line)
    require(match, why + " unexpected order, process result or kernel counters")
    if mode == "rw":
        row["depth"] = int(match["depth"])
        require(row["depth"] < 4096 - 320, why + " stack depth")
    return row


def check(text, mode):
    require(mode in ("rw", "se"), "invalid boot type")
    text = text.replace("\r\n", "\n")
    require(not re.search(r"panic:|watchdog:|VX FAIL|VL |VB |VQS? |G10a |DIOCTEST:", text, re.I),
            mode + " guest failure or mixed tests")
    prefix, start, body = text.partition("VX r=1 ")
    require(start and not re.search(r"VX |VXK|VLK|LIFEVXD|dpmi: client exits|ALL TESTS DONE", prefix),
            mode + " missing or duplicate start")
    tail = "VX DONE\n"
    if mode == "rw":
        tail += "dpmi: client exits with code 0\nALL TESTS DONE\n"
    require(body.endswith(tail), mode + " completion or exit")
    chunks = re.split(r"(?m)(?=^VX r=)", start + body[:-len(tail)])[1:]
    require(len(chunks) == 3, mode + " missing or duplicate rounds")
    rows = [check_round(chunk, mode, i) for i, chunk in enumerate(chunks, 1)]
    return dict(mode=mode, traces=[row["trace"] for row in rows], rounds=rows)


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
            require(ref["traces"] == result["traces"], "order differs from SE")
            result["reference"] = dict(traces=ref["traces"], exact_order_match=True, differences=[])
    except (OSError, ValueError) as exc:
        raise SystemExit(f"VX FAIL {exc}") from exc
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
